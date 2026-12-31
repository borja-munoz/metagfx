// ============================================================================
// src/app/ApplicationMirror.cpp
//
// Planar mirror reflections: the scene is drawn from a camera reflected across the
// mirror plane into an offscreen texture, which the mirror surface then samples.
// ============================================================================
#include "Application.h"
#include "BindingLayout.h"
#include "metagfx/core/Logger.h"
#include "metagfx/rhi/Buffer.h"
#include "metagfx/rhi/CommandBuffer.h"
#include "metagfx/rhi/DescriptorSet.h"
#include "metagfx/rhi/GraphicsDevice.h"
#include "metagfx/rhi/Pipeline.h"
#include "metagfx/rhi/SwapChain.h"
#include "metagfx/rhi/Texture.h"
#include "metagfx/scene/Camera.h"
#include "metagfx/scene/Material.h"
#include "metagfx/scene/Mesh.h"
#include "metagfx/scene/Model.h"

#include <glm/gtc/matrix_transform.hpp>
#include <cfloat>

namespace metagfx {

namespace {

// Must match mirror.vert / mirror.frag
struct MirrorTransforms {
    glm::mat4 mvp;
    glm::mat4 reflectionMVP;
};

struct MirrorParams {
    glm::vec4 tint;
    glm::vec4 baseColor;
};

} // namespace

Application::ActiveMirror Application::ResolveActiveMirror() const {
    ActiveMirror mirror;
    if (!m_Model || !m_Model->IsValid()) return mirror;

    const glm::vec3 eye = m_Camera->GetPosition();

    // Instancing repeats the mirror mesh at several places, so one plane cannot represent it
    if (m_EnableSceneMirror && m_SceneMirror.valid && !m_EnableInstancing) {
        mirror.active    = true;
        mirror.fromScene = true;
        mirror.plane     = GetMirrorPlane(m_SceneMirror, eye);
    } else if (m_EnableMirror && m_MirrorMesh && m_MirrorMesh->IsValid()) {
        PlanarMirror floor;
        floor.minOffset = floor.maxOffset = m_MirrorY;
        mirror.active = true;
        mirror.plane  = GetMirrorPlane(floor, eye);
    }
    return mirror;
}

void Application::CreateMirrorMesh() {
    // Unit quad in the XZ plane; placed with a model matrix
    const glm::vec3 up(0.0f, 1.0f, 0.0f);
    std::vector<Vertex> vertices = {
        { { -1.0f, 0.0f, -1.0f }, up, { 0.0f, 0.0f } },
        { {  1.0f, 0.0f, -1.0f }, up, { 1.0f, 0.0f } },
        { {  1.0f, 0.0f,  1.0f }, up, { 1.0f, 1.0f } },
        { { -1.0f, 0.0f,  1.0f }, up, { 0.0f, 1.0f } },
    };
    std::vector<uint32_t> indices = { 0, 2, 1, 2, 0, 3 };

    m_MirrorMesh = std::make_unique<Mesh>();
    if (!m_MirrorMesh->Initialize(m_Device.get(), vertices, indices)) {
        METAGFX_ERROR << "Failed to create mirror mesh";
        m_MirrorMesh.reset();
    }
}

void Application::UpdateMirrorPlacement() {
    m_SceneMirror = PlanarMirror{};

    glm::vec3 minBounds, maxBounds;
    if (!m_Model || !m_Model->IsValid() || !m_Model->GetBoundingBox(minBounds, maxBounds)) return;

    // Just below the model, so a flat base does not z-fight with the mirror
    const glm::vec3 size = maxBounds - minBounds;
    m_MirrorY    = minBounds.y - 0.001f * glm::max(size.y, 0.001f);
    m_MirrorSize = 1.5f * glm::max(size.x, size.z);

    m_SceneMirror = FindPlanarMirror(*m_Model);
    if (m_SceneMirror.valid) {
        METAGFX_INFO << "Scene mirror found: mesh " << m_SceneMirror.meshIndex
                     << ", normal (" << m_SceneMirror.normal.x << ", " << m_SceneMirror.normal.y
                     << ", " << m_SceneMirror.normal.z << "), area " << m_SceneMirror.area;
    }
}

void Application::CreateMirrorBuffers() {
    using namespace rhi;

    auto createUniformBuffer = [this](uint64 size) {
        BufferDesc desc{};
        desc.size        = size;
        desc.usage       = BufferUsage::Uniform;
        desc.memoryUsage = MemoryUsage::CPUToGPU;
        return m_Device->CreateBuffer(desc);
    };

    for (uint32 frame = 0; frame < 2; ++frame) {
        m_ReflectionUniformBuffers[frame]      = createUniformBuffer(sizeof(UniformBufferObject));
        m_ReflectionPushConstantBuffer[frame]  = createUniformBuffer(sizeof(ModelPushConstants));
        m_MirrorTransformsBuffer[frame]        = createUniformBuffer(sizeof(MirrorTransforms));
        m_MirrorParamsBuffer[frame]            = createUniformBuffer(sizeof(MirrorParams));
    }
}

void Application::CreateMirrorDescriptorSets() {
    using namespace rhi;

    for (uint32 frame = 0; frame < 2; ++frame) {
        DescriptorSetDesc desc;
        desc.bindings = {
            { MirrorBindings::TRANSFORMS, DescriptorType::UniformBuffer,  ShaderStage::Vertex,   m_MirrorTransformsBuffer[frame], nullptr, nullptr },
            { MirrorBindings::PARAMS,     DescriptorType::UniformBuffer,  ShaderStage::Fragment, m_MirrorParamsBuffer[frame],     nullptr, nullptr },
            { MirrorBindings::REFLECTION, DescriptorType::SampledTexture, ShaderStage::Fragment, nullptr, m_ReflectionColorTexture, m_CubemapSampler },
        };
        desc.debugName = "MirrorDescriptorSet";
        m_MirrorDescriptorSet[frame] = m_Device->CreateDescriptorSet(desc);
    }
}

void Application::CreateMirrorPipeline() {
    using namespace rhi;

    std::vector<uint8> vertShaderCode = {
        #include "mirror.vert.spv.inl"
    };
    std::vector<uint8> fragShaderCode = {
        #include "mirror.frag.spv.inl"
    };

    ShaderDesc vertShaderDesc{};
    vertShaderDesc.stage = ShaderStage::Vertex;
    vertShaderDesc.code = vertShaderCode;
    vertShaderDesc.entryPoint = "main";

    ShaderDesc fragShaderDesc{};
    fragShaderDesc.stage = ShaderStage::Fragment;
    fragShaderDesc.code = fragShaderCode;
    fragShaderDesc.entryPoint = "main";

    PipelineDesc pipelineDesc{};
    pipelineDesc.vertexShader = m_Device->CreateShader(vertShaderDesc);
    pipelineDesc.fragmentShader = m_Device->CreateShader(fragShaderDesc);
    pipelineDesc.vertexInput.stride = sizeof(Vertex);
    pipelineDesc.vertexInput.attributes = {
        { 0, Format::R32G32B32_SFLOAT, 0, 0 }  // position
    };
    pipelineDesc.topology = PrimitiveTopology::TriangleList;
    pipelineDesc.rasterization.cullMode = CullMode::None;  // Visible from both sides
    pipelineDesc.rasterization.frontFace = FrontFace::CounterClockwise;
    pipelineDesc.depthStencil.depthTestEnable = true;
    pipelineDesc.depthStencil.depthWriteEnable = true;
    pipelineDesc.depthStencil.depthCompareOp = CompareOp::Less;
    pipelineDesc.descriptorSetLayout = m_MirrorDescriptorSet[0];
    if (m_Config.graphicsAPI == GraphicsAPI::WebGPU) {
        pipelineDesc.colorAttachments = { ColorAttachmentState{} };
    }

    m_Device->SetActiveDescriptorSetLayout(m_MirrorDescriptorSet[0]);
    m_MirrorPipeline = m_Device->CreateGraphicsPipeline(pipelineDesc);
    m_Device->SetActiveDescriptorSetLayout(m_DescriptorSet[0]);

    METAGFX_INFO << "Mirror pipeline created";
}

// Creates whatever the active mirror still needs. Scenes without a mirror pay nothing.
void Application::EnsureMirrorResources() {
    using namespace rhi;

    auto swapChain = m_Device->GetSwapChain();
    const uint32 width  = swapChain->GetWidth();
    const uint32 height = swapChain->GetHeight();

    // First use, or the window was resized
    if (!m_ReflectionColorTexture ||
        m_ReflectionColorTexture->GetWidth() != width ||
        m_ReflectionColorTexture->GetHeight() != height) {
        m_Device->WaitIdle();

        TextureDesc colorDesc{};
        colorDesc.width = width;
        colorDesc.height = height;
        colorDesc.format = swapChain->GetFormat();  // Pipelines are created for this format
        colorDesc.usage = TextureUsage::ColorAttachment | TextureUsage::Sampled;
        colorDesc.debugName = "ReflectionColor";
        m_ReflectionColorTexture = m_Device->CreateTexture(colorDesc);

        TextureDesc depthDesc{};
        depthDesc.width = width;
        depthDesc.height = height;
        depthDesc.format = Format::D32_SFLOAT;
        depthDesc.usage = TextureUsage::DepthStencilAttachment;
        depthDesc.debugName = "ReflectionDepth";
        m_ReflectionDepthTexture = m_Device->CreateTexture(depthDesc);

        CreateMirrorDescriptorSets();
        METAGFX_INFO << "Reflection targets created: " << width << "x" << height;
    }

    if (!m_MirrorPipeline) {
        CreateMirrorPipeline();
    }

    if (m_ReflectionMeshDescriptorSets.size() != m_MeshMaterialBuffers.size()) {
        BuildMeshDescriptorSets(m_ReflectionMeshDescriptorSets,
                                m_ReflectionUniformBuffers, m_ReflectionPushConstantBuffer);
    }

    if (!m_ReflectionSkyboxDescriptorSet[0] && m_EnvironmentMap) {
        BuildSkyboxDescriptorSets(m_ReflectionSkyboxDescriptorSet, m_ReflectionUniformBuffers);
    }
}

Application::MirrorSurface Application::GetMirrorSurface(const ActiveMirror& mirror,
                                                         const UniformBufferObject& mainCamera) const {
    MirrorSurface surface;
    glm::mat4 model(1.0f);  // Scene meshes are already in world space
    if (mirror.fromScene) {
        surface.mesh = m_Model->GetMeshes()[m_SceneMirror.meshIndex].get();
    } else {
        surface.mesh = m_MirrorMesh.get();
        const glm::vec3 center = m_Model->GetCenter();
        model = glm::translate(model, glm::vec3(center.x, m_MirrorY, center.z));
        model = glm::scale(model, glm::vec3(m_MirrorSize, 1.0f, m_MirrorSize));
    }

    surface.mvp = mainCamera.projection * mainCamera.view * model;
    surface.reflectionMVP =
        mainCamera.projection * mainCamera.view * ReflectionMatrix(mirror.plane) * model;
    if (m_Config.graphicsAPI != rhi::GraphicsAPI::Vulkan) {
        // Clip-space Y points up here but texture rows go down, so flip the lookup
        surface.reflectionMVP =
            glm::scale(glm::mat4(1.0f), glm::vec3(1.0f, -1.0f, 1.0f)) * surface.reflectionMVP;
    }
    return surface;
}

// The part of the reflection texture that the mirror looks up. Empty if it is out of view.
rhi::Rect2D Application::GetReflectionArea(const MirrorSurface& surface) const {
    const glm::vec2 size(m_ReflectionColorTexture->GetWidth(), m_ReflectionColorTexture->GetHeight());
    glm::vec2 lower(FLT_MAX), upper(-FLT_MAX);
    for (const Vertex& vertex : surface.mesh->GetVertices()) {
        const glm::vec4 clip = surface.reflectionMVP * glm::vec4(vertex.position, 1.0f);
        if (clip.w < 1e-3f) {  // Reaches behind the camera
            lower = glm::vec2(0.0f);
            upper = size;
            break;
        }
        const glm::vec2 pixel = (glm::vec2(clip) / clip.w * 0.5f + 0.5f) * size;
        lower = glm::min(lower, pixel);
        upper = glm::max(upper, pixel);
    }
    // Neighboring pixels are read too when filtering
    lower = glm::clamp(glm::floor(lower) - 2.0f, glm::vec2(0.0f), size);
    upper = glm::clamp(glm::ceil(upper) + 2.0f, glm::vec2(0.0f), size);

    rhi::Rect2D area;
    if (upper.x <= lower.x || upper.y <= lower.y) return area;
    area.x = static_cast<int32>(lower.x);
    area.y = static_cast<int32>(lower.y);
    area.width = static_cast<uint32>(upper.x - lower.x);
    area.height = static_cast<uint32>(upper.y - lower.y);
    return area;
}

void Application::RenderReflectionPass(Ref<rhi::CommandBuffer> cmd, const ActiveMirror& mirror,
                                       const UniformBufferObject& mainCamera) {
    using namespace rhi;

    const glm::mat4 reflection = ReflectionMatrix(mirror.plane);

    UniformBufferObject reflectedCamera = mainCamera;
    reflectedCamera.view = mainCamera.view * reflection;
    m_ReflectionUniformBuffers[m_CurrentFrame]->CopyData(&reflectedCamera, sizeof(reflectedCamera));

    ModelPushConstants constants = MakeModelPushConstants();
    constants.cameraPosition = reflection * glm::vec4(m_Camera->GetPosition(), 1.0f);
    constants.clipPlane = mirror.plane;
    m_ReflectionPushConstantBuffer[m_CurrentFrame]->CopyData(&constants, sizeof(constants));

    ClearValue colorClear{};
    colorClear.color[3] = 1.0f;
    ClearValue depthClear{};
    depthClear.depthStencil.depth = 1.0f;

    cmd->BeginRendering({ m_ReflectionColorTexture }, m_ReflectionDepthTexture, { colorClear, depthClear });

    Viewport viewport{};
    viewport.width = static_cast<float>(m_ReflectionColorTexture->GetWidth());
    viewport.height = static_cast<float>(m_ReflectionColorTexture->GetHeight());
    cmd->SetViewport(viewport);

    const Rect2D area = GetReflectionArea(GetMirrorSurface(mirror, mainCamera));
    if (area.width == 0) {
        cmd->EndRendering();
        return;
    }
    cmd->SetScissor(area);

    // Not frustum culled: objects outside the main view can still be visible in the mirror
    const int instanceCount = static_cast<int>(m_InstanceTransforms.size());
    // Depth is not drawn first here: its shader cannot leave out what is behind the mirror
    DrawModelMeshes(cmd, m_ReflectionMeshDescriptorSets, instanceCount,
                    mirror.fromScene ? m_SceneMirror.meshIndex : NO_MESH, false);

    if (m_ShowSkybox) {
        DrawSkybox(cmd, m_ReflectionSkyboxDescriptorSet[m_CurrentFrame]);
    }

    cmd->EndRendering();
}

void Application::DrawMirrorSurface(Ref<rhi::CommandBuffer> cmd, const ActiveMirror& mirror,
                                    const UniformBufferObject& mainCamera) {
    const MirrorSurface surface = GetMirrorSurface(mirror, mainCamera);
    const Mesh* mesh = surface.mesh;
    MirrorParams params{};
    if (mirror.fromScene) {
        params.tint = glm::vec4(mesh->GetMaterial()->GetAlbedo(), 1.0f);
    } else {
        params.tint = glm::vec4(1.0f, 1.0f, 1.0f, m_MirrorReflectivity);
        params.baseColor = glm::vec4(0.05f, 0.05f, 0.05f, 1.0f);
    }

    const MirrorTransforms transforms{ surface.mvp, surface.reflectionMVP };
    m_MirrorTransformsBuffer[m_CurrentFrame]->CopyData(&transforms, sizeof(transforms));
    m_MirrorParamsBuffer[m_CurrentFrame]->CopyData(&params, sizeof(params));

    cmd->BindPipeline(m_MirrorPipeline);
    cmd->BindDescriptorSet(m_MirrorPipeline, m_MirrorDescriptorSet[m_CurrentFrame], 0);
    cmd->BindVertexBuffer(mesh->GetVertexBuffer());
    cmd->BindIndexBuffer(mesh->GetIndexBuffer());
    cmd->DrawIndexed(mesh->GetIndexCount());
    m_Metrics.drawCalls++;
}

void Application::ReleaseMirrorResources() {
    m_MirrorPipeline.reset();
    m_ReflectionMeshDescriptorSets.clear();
    for (uint32 frame = 0; frame < 2; ++frame) {
        m_MirrorDescriptorSet[frame].reset();
        m_ReflectionSkyboxDescriptorSet[frame].reset();
        m_ReflectionUniformBuffers[frame].reset();
        m_ReflectionPushConstantBuffer[frame].reset();
        m_MirrorTransformsBuffer[frame].reset();
        m_MirrorParamsBuffer[frame].reset();
    }
    m_MirrorMesh.reset();
    m_ReflectionColorTexture.reset();
    m_ReflectionDepthTexture.reset();
}

} // namespace metagfx
