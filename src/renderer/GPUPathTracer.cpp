// ============================================================================
// src/renderer/GPUPathTracer.cpp
// ============================================================================
#include "metagfx/renderer/GPUPathTracer.h"

#include "CameraRays.h"
#include "SkyBuffer.h"
#include "metagfx/renderer/RayTracingMaterials.h"
#include "metagfx/renderer/RayTracingScene.h"
#include "metagfx/rhi/Buffer.h"
#include "metagfx/rhi/CommandBuffer.h"
#include "metagfx/rhi/DescriptorSet.h"
#include "metagfx/rhi/GraphicsDevice.h"
#include "metagfx/rhi/Pipeline.h"
#include "metagfx/rhi/Shader.h"

#include <algorithm>
#include <chrono>
#include <cstring>

namespace metagfx {

using namespace rhi;

namespace {

const std::vector<uint8> SHADER = {
#include "path_trace.comp.spv.inl"
};
const std::vector<uint8> HARDWARE_SHADER = {
#include "path_trace_hardware.comp.spv.inl"
};

constexpr uint32 WORKGROUP_SIZE = 8;  // In both directions, set in the shader
static_assert(GPUPathTracer::ROW_STEP == WORKGROUP_SIZE);

// These match path_trace.comp
struct SettingsUniforms {
    CameraRays camera;
    glm::uvec2 size;
    uint32 firstRow, endRow;
    uint32 sample;
    uint32 maxBounces;
    uint32 strategy;
    uint32 straightGlass;
};
static_assert(sizeof(SettingsUniforms) == 128);

// For Render(). Windows gives up after about 2 s.
constexpr double TARGET_SECONDS = 0.1;

} // namespace

// Also matches path_trace.comp
struct GPUPathTracer::SmallLights {
    static constexpr size_t MAX_COUNT = 16;  // As many as a Scene can have
    uint32 count = 0;
    uint32 padding[3]{};
    LightData lights[MAX_COUNT]{};
    LightShape shapes[MAX_COUNT]{};
};

GPUPathTracer::GPUPathTracer(Ref<GraphicsDevice> device) : m_Device(std::move(device)), m_SmallLights(new SmallLights{}) {}
GPUPathTracer::~GPUPathTracer() = default;

std::unique_ptr<GPUPathTracer> GPUPathTracer::Create(Ref<GraphicsDevice> device, const RayTracingScene& scene,
                                                     const RayTracingMaterials& materials, const PathTracerLighting& lighting) {
    std::unique_ptr<GPUPathTracer> tracer(new GPUPathTracer(device));
    tracer->m_Sky = CreateSkyBuffer(*device, lighting.sky.get());
    if (!tracer->m_Sky) return nullptr;

    BufferDesc desc{};
    desc.usage = BufferUsage::Uniform;
    desc.memoryUsage = MemoryUsage::CPUToGPU;
    for (Frame& frame : tracer->m_Frames) {
        desc.size = sizeof(SettingsUniforms);
        frame.settings = device->CreateBuffer(desc);
        desc.size = sizeof(SmallLights);
        frame.lights = device->CreateBuffer(desc);
    }

    tracer->SetSmallLights(lighting);
    tracer->SetScene(scene, materials);
    const Ref<Image> image = tracer->CreateImage(1, 1);  // The pipeline needs a descriptor set

    ShaderDesc shaderDesc{};
    shaderDesc.stage = ShaderStage::Compute;
    shaderDesc.code = scene.GetPath() == RayTracingSupport::Hardware ? HARDWARE_SHADER : SHADER;
    ComputePipelineDesc pipelineDesc;
    pipelineDesc.shader = device->CreateShader(shaderDesc);
    pipelineDesc.descriptorSetLayout = image->sets[0];
    pipelineDesc.debugName = "Path tracer";
    tracer->m_Pipeline = device->CreateComputePipeline(pipelineDesc);
    return tracer->m_Pipeline ? std::move(tracer) : nullptr;
}

void GPUPathTracer::SetScene(const RayTracingScene& scene, const RayTracingMaterials& materials) {
    m_SceneBindings = scene.GetBindings(ShaderStage::Compute, 0);
    const auto bindings = materials.GetBindings(ShaderStage::Compute, 12);
    m_SceneBindings.insert(m_SceneBindings.end(), bindings.begin(), bindings.end());
    m_HasGlass = materials.HasGlass();
}

Ref<GPUPathTracer::Image> GPUPathTracer::CreateImage(uint32 width, uint32 height) const {
    BufferDesc bufferDesc{};
    bufferDesc.size = static_cast<uint64>(width) * height * sizeof(glm::vec4);
    if (bufferDesc.size == 0 || bufferDesc.size > m_Device->GetDeviceInfo().maxStorageBufferSize) return nullptr;
    bufferDesc.usage = BufferUsage::Storage | BufferUsage::TransferSrc;
    bufferDesc.memoryUsage = MemoryUsage::GPUOnly;
    bufferDesc.debugName = "Path-traced image";
    auto image = CreateRef<Image>(Image{ width, height, m_Device->CreateBuffer(bufferDesc), {} });

    for (uint32 i = 0; i < FRAMES_IN_FLIGHT; ++i) {
        const auto compute = ShaderStage::Compute;
        DescriptorSetDesc desc;
        desc.bindings = m_SceneBindings;
        desc.bindings.push_back({ 4, DescriptorType::StorageBuffer, compute, m_Sky, nullptr, nullptr });
        desc.bindings.push_back({ 5, DescriptorType::UniformBuffer, compute, m_Frames[i].settings, nullptr, nullptr });
        desc.bindings.push_back({ 6, DescriptorType::UniformBuffer, compute, m_Frames[i].lights, nullptr, nullptr });
        desc.bindings.push_back({ 7, DescriptorType::ReadWriteStorageBuffer, compute, image->sums, nullptr, nullptr });
        image->sets[i] = m_Device->CreateDescriptorSet(desc);
        image->sets[i]->Update();
    }
    return image;
}

bool GPUPathTracer::SetSmallLights(const PathTracerLighting& lighting) {
    SmallLights lights;
    for (size_t i = 0; i < lighting.lights.size(); ++i) {
        if (lighting.lights[i].positionAndType.w == static_cast<float>(LightType::Area)) continue;  // They stand for meshes
        if (lights.count == SmallLights::MAX_COUNT) break;
        lights.lights[lights.count] = lighting.lights[i];
        if (i < lighting.shapes.size()) lights.shapes[lights.count] = lighting.shapes[i];
        ++lights.count;
    }
    if (std::memcmp(&lights, m_SmallLights.get(), sizeof(lights)) == 0) return false;
    *m_SmallLights = lights;
    return true;
}

void GPUPathTracer::Trace(CommandBuffer& cmd, uint32 frameIndex, const Image& image, const Camera& camera,
                          const PathTracerSettings& settings, uint32 sample, uint32 firstRow, uint32 rowCount) {
    Frame& frame = m_Frames[frameIndex];
    const uint32 width = std::min(settings.width, image.width), height = std::min(settings.height, image.height);
    SettingsUniforms uniforms{};
    uniforms.camera = CameraRays(camera, width, height);
    uniforms.size = { width, height };
    uniforms.firstRow = firstRow;
    uniforms.endRow = std::min(firstRow + rowCount, height);
    uniforms.sample = sample;
    uniforms.maxBounces = settings.maxBounces;
    uniforms.strategy = static_cast<uint32>(settings.strategy);
    uniforms.straightGlass = !settings.exactGlass && m_HasGlass;  // Only worth the time if there is something to go through
    if (uniforms.endRow <= firstRow) return;
    frame.settings->CopyData(&uniforms, sizeof(uniforms));
    frame.lights->CopyData(m_SmallLights.get(), sizeof(SmallLights));

    cmd.BufferMemoryBarrier(image.sums, BufferAccess::ComputeWrite, BufferAccess::ComputeWrite);  // By the sample before
    cmd.BindPipeline(m_Pipeline);
    cmd.BindDescriptorSet(m_Pipeline, image.sets[frameIndex]);
    cmd.Dispatch((width + WORKGROUP_SIZE - 1) / WORKGROUP_SIZE,
                 (uniforms.endRow - firstRow + WORKGROUP_SIZE - 1) / WORKGROUP_SIZE);
}

std::vector<glm::vec3> GPUPathTracer::Read(const Image& image) const {
    BufferDesc desc{};
    desc.size = image.sums->GetSize();
    desc.usage = BufferUsage::TransferDst;
    desc.memoryUsage = MemoryUsage::GPUToCPU;
    const auto readback = m_Device->CreateBuffer(desc);
    auto cmd = m_Device->CreateCommandBuffer();
    cmd->Begin();
    cmd->BufferMemoryBarrier(image.sums, BufferAccess::ComputeWrite, BufferAccess::CopyRead);
    cmd->CopyBuffer(image.sums, readback, desc.size);
    cmd->BufferMemoryBarrier(readback, BufferAccess::CopyWrite, BufferAccess::HostRead);
    cmd->End();
    m_Device->SubmitAndWait(cmd);

    std::vector<glm::vec3> colors(static_cast<size_t>(image.width) * image.height, glm::vec3(0.0f));
    if (const auto* sums = static_cast<const glm::vec4*>(readback->Map())) {
        for (size_t i = 0; i < colors.size(); ++i) colors[i] = glm::vec3(sums[i]) / std::max(sums[i].w, 1.0f);
        readback->Unmap();
    }
    return colors;
}

std::vector<glm::vec3> GPUPathTracer::Render(const Camera& camera, const PathTracerSettings& settings,
                                             const std::function<void(float)>& progress) {
    const Ref<Image> image = CreateImage(settings.width, settings.height);
    if (!image) return {};
    if (settings.samples == 0) return std::vector<glm::vec3>(static_cast<size_t>(image->width) * image->height, glm::vec3(0.0f));

    const uint32 steps = (image->height + ROW_STEP - 1) / ROW_STEP;  // Of rows
    uint32 batch = std::min(steps, 4u);
    for (uint32 sample = 0; sample < settings.samples; ++sample) {
        for (uint32 step = 0; step < steps;) {
            const uint32 count = std::min(batch, steps - step);
            const auto start = std::chrono::steady_clock::now();
            auto cmd = m_Device->CreateCommandBuffer();
            cmd->Begin();
            Trace(*cmd, 0, *image, camera, settings, sample, step * ROW_STEP, count * ROW_STEP);
            cmd->End();
            m_Device->SubmitAndWait(cmd);
            step += count;

            // Some rows take longer than others, so it only grows slowly
            const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
            const double wanted = count * TARGET_SECONDS / std::max(seconds, 1e-6);
            batch = static_cast<uint32>(std::clamp(wanted, 1.0, static_cast<double>(std::min(2 * batch, steps))));
            if (progress) {
                progress(static_cast<float>((sample + static_cast<double>(step) / steps) / settings.samples));
            }
        }
    }
    return Read(*image);
}

uint64 GPUPathTracer::GetMemory() const {
    return m_Sky->GetSize();
}

} // namespace metagfx
