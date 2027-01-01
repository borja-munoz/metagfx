// ============================================================================
// src/renderer/RayTracingView.cpp
// ============================================================================
#include "metagfx/renderer/RayTracingView.h"

#include "metagfx/core/Logger.h"
#include "metagfx/renderer/RayTracingMaterials.h"
#include "metagfx/renderer/RayTracingScene.h"
#include "metagfx/rhi/Buffer.h"
#include "metagfx/rhi/CommandBuffer.h"
#include "metagfx/rhi/DescriptorSet.h"
#include "metagfx/rhi/GraphicsDevice.h"
#include "metagfx/rhi/Pipeline.h"
#include "metagfx/rhi/Sampler.h"
#include "metagfx/rhi/Shader.h"
#include "metagfx/rhi/Texture.h"
#include "metagfx/scene/Camera.h"

namespace metagfx {

using namespace rhi;

namespace {

const std::vector<uint8> TRACE_SHADER = {
#include "trace_view.comp.spv.inl"
};
const std::vector<uint8> TRACE_HARDWARE_SHADER = {
#include "trace_view_hardware.comp.spv.inl"
};
const std::vector<uint8> VERTEX_SHADER = {
#include "trace_view.vert.spv.inl"
};
const std::vector<uint8> FRAGMENT_SHADER = {
#include "trace_view.frag.spv.inl"
};

constexpr uint32 WORKGROUP_SIZE = 8;  // In both directions, set in the shader

// Must match trace_view.comp
struct ViewUniforms {
    glm::vec4 start, startPerColumn, startPerRow;
    glm::vec4 offset, offsetPerColumn, offsetPerRow;
    glm::uvec2 size;
    uint32 mode;
    float distanceScale;
    glm::vec3 ambientLight;
    float exposure;
    uint32 enableIBL;
    float iblIntensity;
    uint32 shadowedLights;
    uint32 shadowRays;
    float shadowBias;
    uint32 showSkybox;
    float skyboxLOD;
    uint32 padding;
};
static_assert(sizeof(ViewUniforms) == 160);

// Must match trace_view.frag
struct SizeUniforms {
    glm::uvec2 size;
    glm::uvec2 padding{ 0 };
};

} // namespace

std::unique_ptr<RayTracingView> RayTracingView::Create(Ref<GraphicsDevice> device, const RayTracingScene& scene,
                                                       const RayTracingMaterials& materials,
                                                       const RayTracingLighting& lighting) {
    std::unique_ptr<RayTracingView> view(new RayTracingView(device));
    view->m_Lighting = lighting;
    view->SetScene(scene, materials);

    for (Frame& frame : view->m_Frames) {
        BufferDesc desc{};
        desc.usage = BufferUsage::Uniform;
        desc.memoryUsage = MemoryUsage::CPUToGPU;
        desc.size = sizeof(ViewUniforms);
        frame.view = device->CreateBuffer(desc);
        desc.size = sizeof(SizeUniforms);
        frame.size = device->CreateBuffer(desc);
    }
    if (!view->Prepare(1, 1)) return nullptr;  // The pipelines need descriptor sets
    if (!view->CreatePipelines(scene.GetPath() == RayTracingSupport::Hardware)) return nullptr;
    return view;
}

void RayTracingView::SetScene(const RayTracingScene& scene, const RayTracingMaterials& materials) {
    m_SceneBindings = scene.GetBindings(ShaderStage::Compute, 0);
    const auto bindings = materials.GetBindings(ShaderStage::Compute, 12);
    m_SceneBindings.insert(m_SceneBindings.end(), bindings.begin(), bindings.end());
    if (m_Width > 0) CreateDescriptorSets();
}

bool RayTracingView::Prepare(uint32 width, uint32 height) {
    if (width == m_Width && height == m_Height) return true;
    BufferDesc desc{};
    desc.size = static_cast<uint64>(width) * height * sizeof(uint32);
    if (desc.size == 0 || desc.size > m_Device->GetDeviceInfo().maxStorageBufferSize) return false;

    m_Device->WaitIdle();  // Frames in flight use the old buffers
    desc.usage = BufferUsage::Storage;
    desc.memoryUsage = MemoryUsage::GPUOnly;
    desc.debugName = "Ray-traced view";
    for (Frame& frame : m_Frames) {
        frame.pixels = m_Device->CreateBuffer(desc);
        const SizeUniforms size{ { width, height } };
        frame.size->CopyData(&size, sizeof(size));
    }
    m_Width = width;
    m_Height = height;
    CreateDescriptorSets();
    return true;
}

void RayTracingView::CreateDescriptorSets() {
    for (Frame& frame : m_Frames) {
        const auto compute = ShaderStage::Compute, fragment = ShaderStage::Fragment;
        DescriptorSetDesc desc;
        desc.bindings = m_SceneBindings;
        const auto add = [&](uint32 binding, DescriptorType type, const Ref<Buffer>& buffer, const Ref<Texture>& texture) {
            desc.bindings.push_back({ binding, type, compute, buffer, texture, texture ? m_Lighting.sampler : nullptr });
        };
        add(4, DescriptorType::SampledTexture, nullptr, m_Lighting.irradiance);
        add(6, DescriptorType::SampledTexture, nullptr, m_Lighting.prefiltered);
        add(8, DescriptorType::SampledTexture, nullptr, m_Lighting.environment);
        add(10, DescriptorType::SampledTexture, nullptr, m_Lighting.brdfLUT);
        add(19, DescriptorType::UniformBuffer, frame.view, nullptr);
        add(20, DescriptorType::UniformBuffer, m_Lighting.lights, nullptr);
        add(21, DescriptorType::ReadWriteStorageBuffer, frame.pixels, nullptr);
        frame.traceSet = m_Device->CreateDescriptorSet(desc);
        frame.traceSet->Update();

        desc.bindings = {
            { 0, DescriptorType::UniformBuffer, fragment, frame.size, nullptr, nullptr },
            { 1, DescriptorType::StorageBuffer, fragment, frame.pixels, nullptr, nullptr },
        };
        frame.drawSet = m_Device->CreateDescriptorSet(desc);
        frame.drawSet->Update();
    }
}

bool RayTracingView::CreatePipelines(bool hardware) {
    auto createShader = [this](ShaderStage stage, const std::vector<uint8>& code) {
        ShaderDesc desc{};
        desc.stage = stage;
        desc.code = code;
        desc.entryPoint = "main";
        return m_Device->CreateShader(desc);
    };

    ComputePipelineDesc traceDesc;
    traceDesc.shader = createShader(ShaderStage::Compute, hardware ? TRACE_HARDWARE_SHADER : TRACE_SHADER);
    traceDesc.descriptorSetLayout = m_Frames[0].traceSet;
    traceDesc.debugName = "Ray-traced view";
    m_TracePipeline = m_Device->CreateComputePipeline(traceDesc);

    PipelineDesc drawDesc{};
    drawDesc.vertexShader = createShader(ShaderStage::Vertex, VERTEX_SHADER);
    drawDesc.fragmentShader = createShader(ShaderStage::Fragment, FRAGMENT_SHADER);
    drawDesc.rasterization.cullMode = CullMode::None;
    // Changes nothing, but tells the backends that there is a depth buffer
    drawDesc.depthStencil.depthTestEnable = true;
    drawDesc.depthStencil.depthWriteEnable = false;
    drawDesc.depthStencil.depthCompareOp = CompareOp::Always;
    drawDesc.colorAttachments = { ColorAttachmentState{} };
    drawDesc.descriptorSetLayout = m_Frames[0].drawSet;
    m_Device->SetActiveDescriptorSetLayout(m_Frames[0].drawSet);
    m_DrawPipeline = m_Device->CreateGraphicsPipeline(drawDesc);
    return m_TracePipeline && m_DrawPipeline;
}

void RayTracingView::Trace(CommandBuffer& cmd, uint32 frameIndex, const Camera& camera,
                           const RayTracingViewSettings& settings) {
    Frame& frame = m_Frames[frameIndex];
    const Ray corner = camera.GetRay({ 0.0f, 0.0f });
    const Ray right = camera.GetRay({ 1.0f, 0.0f }), down = camera.GetRay({ 0.0f, 1.0f });
    const float width = static_cast<float>(m_Width), height = static_cast<float>(m_Height);
    auto offset = [](const Ray& ray) { return ray.tMax * ray.direction; };

    ViewUniforms uniforms{};
    uniforms.start = glm::vec4(corner.origin, 0.0f);
    uniforms.startPerColumn = glm::vec4((right.origin - corner.origin) / width, 0.0f);
    uniforms.startPerRow = glm::vec4((down.origin - corner.origin) / height, 0.0f);
    uniforms.offset = glm::vec4(offset(corner), 0.0f);
    uniforms.offsetPerColumn = glm::vec4((offset(right) - offset(corner)) / width, 0.0f);
    uniforms.offsetPerRow = glm::vec4((offset(down) - offset(corner)) / height, 0.0f);
    uniforms.size = { m_Width, m_Height };
    uniforms.mode = static_cast<uint32>(settings.mode);
    uniforms.distanceScale = settings.distanceScale;
    uniforms.ambientLight = settings.ambientLight;
    uniforms.exposure = settings.exposure;
    uniforms.enableIBL = settings.enableIBL;
    uniforms.iblIntensity = settings.iblIntensity;
    uniforms.shadowedLights = settings.shadowedLights;
    uniforms.shadowRays = settings.shadowRays;
    uniforms.shadowBias = settings.shadowBias;
    uniforms.showSkybox = settings.showSkybox;
    uniforms.skyboxLOD = settings.skyboxLOD;
    frame.view->CopyData(&uniforms, sizeof(uniforms));

    cmd.BindPipeline(m_TracePipeline);
    cmd.BindDescriptorSet(m_TracePipeline, frame.traceSet);
    cmd.Dispatch((m_Width + WORKGROUP_SIZE - 1) / WORKGROUP_SIZE, (m_Height + WORKGROUP_SIZE - 1) / WORKGROUP_SIZE);
    cmd.BufferMemoryBarrier(frame.pixels, BufferAccess::ComputeWrite, BufferAccess::FragmentRead);
}

void RayTracingView::Draw(CommandBuffer& cmd, uint32 frameIndex) {
    cmd.BindPipeline(m_DrawPipeline);
    cmd.BindDescriptorSet(m_DrawPipeline, m_Frames[frameIndex].drawSet);
    cmd.Draw(3);
}

uint64 RayTracingView::GetMemory() const {
    return FRAMES_IN_FLIGHT * m_Frames[0].pixels->GetSize();
}

} // namespace metagfx
