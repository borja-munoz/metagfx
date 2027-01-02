// ============================================================================
// src/renderer/GPUPathTracer.cpp
// ============================================================================
#include "metagfx/renderer/GPUPathTracer.h"

#include "CameraRays.h"
#include "SkyBuffer.h"
#include "metagfx/core/Logger.h"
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

constexpr size_t MAX_SMALL_LIGHTS = 16;  // As many as a Scene can have
struct SmallLightUniforms {
    uint32 count = 0;
    uint32 padding[3]{};
    LightData lights[MAX_SMALL_LIGHTS]{};
    LightShape shapes[MAX_SMALL_LIGHTS]{};
};

// For Render(). Windows gives up after about 2 s.
constexpr double TARGET_SECONDS = 0.1;

} // namespace

std::unique_ptr<GPUPathTracer> GPUPathTracer::Create(Ref<GraphicsDevice> device, const RayTracingScene& scene,
                                                     const RayTracingMaterials& materials, const PathTracerLighting& lighting) {
    std::unique_ptr<GPUPathTracer> tracer(new GPUPathTracer(device));
    tracer->m_Sky = CreateSkyBuffer(*device, lighting.sky.get());
    if (!tracer->m_Sky) return nullptr;

    SmallLightUniforms lights;
    for (size_t i = 0; i < lighting.lights.size(); ++i) {
        if (lighting.lights[i].positionAndType.w == static_cast<float>(LightType::Area)) continue;  // They stand for meshes
        if (lights.count == MAX_SMALL_LIGHTS) {
            METAGFX_WARN << "Path tracer: only the first " << MAX_SMALL_LIGHTS << " lights without a mesh are used";
            break;
        }
        lights.lights[lights.count] = lighting.lights[i];
        if (i < lighting.shapes.size()) lights.shapes[lights.count] = lighting.shapes[i];
        ++lights.count;
    }
    BufferDesc desc{};
    desc.usage = BufferUsage::Uniform;
    desc.memoryUsage = MemoryUsage::CPUToGPU;
    desc.size = sizeof(lights);
    tracer->m_SmallLights = device->CreateBuffer(desc);
    tracer->m_SmallLights->CopyData(&lights, sizeof(lights));
    desc.size = sizeof(SettingsUniforms);
    for (Frame& frame : tracer->m_Frames) frame.settings = device->CreateBuffer(desc);

    tracer->SetScene(scene, materials);
    if (!tracer->Resize(1, 1)) return nullptr;  // The pipeline needs a descriptor set

    ShaderDesc shaderDesc{};
    shaderDesc.stage = ShaderStage::Compute;
    shaderDesc.code = scene.GetPath() == RayTracingSupport::Hardware ? HARDWARE_SHADER : SHADER;
    ComputePipelineDesc pipelineDesc;
    pipelineDesc.shader = device->CreateShader(shaderDesc);
    pipelineDesc.descriptorSetLayout = tracer->m_Frames[0].set;
    pipelineDesc.debugName = "Path tracer";
    tracer->m_Pipeline = device->CreateComputePipeline(pipelineDesc);
    return tracer->m_Pipeline ? std::move(tracer) : nullptr;
}

void GPUPathTracer::SetScene(const RayTracingScene& scene, const RayTracingMaterials& materials) {
    m_SceneBindings = scene.GetBindings(ShaderStage::Compute, 0);
    const auto bindings = materials.GetBindings(ShaderStage::Compute, 12);
    m_SceneBindings.insert(m_SceneBindings.end(), bindings.begin(), bindings.end());
    m_HasGlass = materials.HasGlass();
    if (m_Width > 0) CreateDescriptorSets();
}

bool GPUPathTracer::Resize(uint32 width, uint32 height) {
    if (width == m_Width && height == m_Height) return true;
    BufferDesc desc{};
    desc.size = static_cast<uint64>(width) * height * sizeof(glm::vec4);
    if (desc.size == 0 || desc.size > m_Device->GetDeviceInfo().maxStorageBufferSize) return false;

    m_Device->WaitIdle();  // Frames in flight use the old buffer
    desc.usage = BufferUsage::Storage | BufferUsage::TransferSrc;
    desc.memoryUsage = MemoryUsage::GPUOnly;
    desc.debugName = "Path-traced image";
    m_Sums = m_Device->CreateBuffer(desc);
    m_Width = width;
    m_Height = height;
    CreateDescriptorSets();
    return true;
}

void GPUPathTracer::CreateDescriptorSets() {
    for (Frame& frame : m_Frames) {
        const auto compute = ShaderStage::Compute;
        DescriptorSetDesc desc;
        desc.bindings = m_SceneBindings;
        desc.bindings.push_back({ 4, DescriptorType::StorageBuffer, compute, m_Sky, nullptr, nullptr });
        desc.bindings.push_back({ 5, DescriptorType::UniformBuffer, compute, frame.settings, nullptr, nullptr });
        desc.bindings.push_back({ 6, DescriptorType::UniformBuffer, compute, m_SmallLights, nullptr, nullptr });
        desc.bindings.push_back({ 7, DescriptorType::ReadWriteStorageBuffer, compute, m_Sums, nullptr, nullptr });
        frame.set = m_Device->CreateDescriptorSet(desc);
        frame.set->Update();
    }
}

void GPUPathTracer::Trace(CommandBuffer& cmd, uint32 frameIndex, const Camera& camera, const PathTracerSettings& settings,
                          uint32 sample, uint32 firstRow, uint32 rowCount) {
    Frame& frame = m_Frames[frameIndex];
    SettingsUniforms uniforms{};
    uniforms.camera = CameraRays(camera, m_Width, m_Height);
    uniforms.size = { m_Width, m_Height };
    uniforms.firstRow = firstRow;
    uniforms.endRow = std::min(firstRow + rowCount, m_Height);
    uniforms.sample = sample;
    uniforms.maxBounces = settings.maxBounces;
    uniforms.strategy = static_cast<uint32>(settings.strategy);
    uniforms.straightGlass = !settings.exactGlass && m_HasGlass;  // Only worth the time if there is something to go through
    if (uniforms.endRow <= firstRow) return;
    frame.settings->CopyData(&uniforms, sizeof(uniforms));

    cmd.BufferMemoryBarrier(m_Sums, BufferAccess::ComputeWrite, BufferAccess::ComputeWrite);  // By the sample before
    cmd.BindPipeline(m_Pipeline);
    cmd.BindDescriptorSet(m_Pipeline, frame.set);
    cmd.Dispatch((m_Width + WORKGROUP_SIZE - 1) / WORKGROUP_SIZE,
                 (uniforms.endRow - firstRow + WORKGROUP_SIZE - 1) / WORKGROUP_SIZE);
}

std::vector<glm::vec3> GPUPathTracer::Read() const {
    BufferDesc desc{};
    desc.size = m_Sums->GetSize();
    desc.usage = BufferUsage::TransferDst;
    desc.memoryUsage = MemoryUsage::GPUToCPU;
    const auto readback = m_Device->CreateBuffer(desc);
    auto cmd = m_Device->CreateCommandBuffer();
    cmd->Begin();
    cmd->BufferMemoryBarrier(m_Sums, BufferAccess::ComputeWrite, BufferAccess::CopyRead);
    cmd->CopyBuffer(m_Sums, readback, desc.size);
    cmd->BufferMemoryBarrier(readback, BufferAccess::CopyWrite, BufferAccess::HostRead);
    cmd->End();
    m_Device->SubmitAndWait(cmd);

    std::vector<glm::vec3> image(static_cast<size_t>(m_Width) * m_Height, glm::vec3(0.0f));
    if (const auto* sums = static_cast<const glm::vec4*>(readback->Map())) {
        for (size_t i = 0; i < image.size(); ++i) image[i] = glm::vec3(sums[i]) / std::max(sums[i].w, 1.0f);
        readback->Unmap();
    }
    return image;
}

std::vector<glm::vec3> GPUPathTracer::Render(const Camera& camera, const PathTracerSettings& settings,
                                             const std::function<void(float)>& progress) {
    if (!Resize(settings.width, settings.height)) return {};
    if (settings.samples == 0) return std::vector<glm::vec3>(static_cast<size_t>(m_Width) * m_Height, glm::vec3(0.0f));

    const uint32 steps = (m_Height + ROW_STEP - 1) / ROW_STEP;  // Of rows
    uint32 batch = std::min(steps, 4u);
    for (uint32 sample = 0; sample < settings.samples; ++sample) {
        for (uint32 step = 0; step < steps;) {
            const uint32 count = std::min(batch, steps - step);
            const auto start = std::chrono::steady_clock::now();
            auto cmd = m_Device->CreateCommandBuffer();
            cmd->Begin();
            Trace(*cmd, 0, camera, settings, sample, step * ROW_STEP, count * ROW_STEP);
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
    return Read();
}

uint64 GPUPathTracer::GetMemory() const {
    return m_Sky->GetSize() + m_Sums->GetSize();
}

} // namespace metagfx
