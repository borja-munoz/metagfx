// ============================================================================
// src/renderer/RayTracingView.cpp
// ============================================================================
#include "metagfx/renderer/RayTracingView.h"

#include "BufferUpload.h"
#include "metagfx/core/Logger.h"
#include "metagfx/renderer/RayTracingScene.h"
#include "metagfx/rhi/Buffer.h"
#include "metagfx/rhi/CommandBuffer.h"
#include "metagfx/rhi/DescriptorSet.h"
#include "metagfx/rhi/GraphicsDevice.h"
#include "metagfx/rhi/Pipeline.h"
#include "metagfx/rhi/Shader.h"
#include "metagfx/scene/Camera.h"
#include "metagfx/scene/Mesh.h"

#include <algorithm>
#include <cmath>
#include <glm/gtc/packing.hpp>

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
};
static_assert(sizeof(ViewUniforms) == 112);

// Must match trace_view.frag
struct SizeUniforms {
    glm::uvec2 size;
    glm::uvec2 padding{ 0 };
};

// Octahedral mapping. The result is never zero.
uint32 PackNormal(const glm::vec3& normal) {
    const glm::vec3 n = normal / (std::abs(normal.x) + std::abs(normal.y) + std::abs(normal.z));
    glm::vec2 p(n);
    if (n.z < 0.0f) {
        p.x = (1.0f - std::abs(n.y)) * (n.x >= 0.0f ? 1.0f : -1.0f);
        p.y = (1.0f - std::abs(n.x)) * (n.y >= 0.0f ? 1.0f : -1.0f);
    }
    return glm::packSnorm2x16(p);
}

bool IsUsable(const glm::vec3& normal) {
    const float length = glm::length(normal);
    return std::isfinite(length) && length > 1e-12f;
}

// The layout that trace_view.comp describes
std::vector<uint32> PackNormals(const std::vector<SceneBVH::MeshView>& meshes) {
    std::vector<uint32> result(meshes.size());
    for (size_t i = 0; i < meshes.size(); ++i) {
        const std::vector<Vertex>& vertices = meshes[i].vertices;
        const std::vector<uint32>& indices = meshes[i].indices;
        result[i] = static_cast<uint32>(result.size());
        for (size_t first = 0; first + 2 < indices.size(); first += 3) {
            const uint32* corners = &indices[first];
            const bool valid = std::max({ corners[0], corners[1], corners[2] }) < vertices.size();
            glm::vec3 fallback(0.0f, 1.0f, 0.0f);
            if (valid) {
                const glm::vec3 a = vertices[corners[0]].position;
                const glm::vec3 normal = glm::cross(vertices[corners[1]].position - a, vertices[corners[2]].position - a);
                if (IsUsable(normal)) fallback = glm::normalize(normal);
            }
            for (int corner = 0; corner < 3; ++corner) {
                const glm::vec3 normal = valid ? vertices[corners[corner]].normal : fallback;
                result.push_back(PackNormal(IsUsable(normal) ? normal : fallback));
            }
        }
    }
    return result;
}

} // namespace

std::unique_ptr<RayTracingView> RayTracingView::Create(Ref<GraphicsDevice> device, const RayTracingScene& scene,
                                                       const std::vector<SceneBVH::MeshView>& meshes,
                                                       const std::vector<glm::mat4>& transforms) {
    std::unique_ptr<RayTracingView> view(new RayTracingView(device));
    const std::vector<uint32> normals = PackNormals(meshes);
    if (!UploadStorageBuffers(*device, { { normals.data(), normals.size() * sizeof(uint32), "Ray tracing normals",
                                           &view->m_Normals } }) ||
        !view->SetTransforms(scene, transforms)) {
        return nullptr;
    }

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

bool RayTracingView::SetTransforms(const RayTracingScene& scene, const std::vector<glm::mat4>& transforms) {
    std::vector<glm::mat4> matrices;
    for (const glm::mat4& transform : transforms) {
        matrices.push_back(glm::mat4(glm::transpose(glm::inverse(glm::mat3(transform)))));
    }
    if (matrices.empty()) return false;
    if (!UploadStorageBuffers(*m_Device, { { matrices.data(), matrices.size() * sizeof(glm::mat4),
                                             "Ray tracing normal matrices", &m_NormalMatrices } })) {
        return false;
    }
    m_SceneBindings = scene.GetBindings(ShaderStage::Compute, 0);
    if (m_Width > 0) CreateDescriptorSets();
    return true;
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
        desc.bindings.push_back({ 4, DescriptorType::UniformBuffer, compute, frame.view, nullptr, nullptr });
        desc.bindings.push_back({ 5, DescriptorType::StorageBuffer, compute, m_Normals, nullptr, nullptr });
        desc.bindings.push_back({ 6, DescriptorType::StorageBuffer, compute, m_NormalMatrices, nullptr, nullptr });
        desc.bindings.push_back({ 7, DescriptorType::ReadWriteStorageBuffer, compute, frame.pixels, nullptr, nullptr });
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

void RayTracingView::Trace(CommandBuffer& cmd, uint32 frameIndex, const Camera& camera, RayTracingViewMode mode,
                           float distanceScale) {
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
    uniforms.mode = static_cast<uint32>(mode);
    uniforms.distanceScale = distanceScale;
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
    return m_Normals->GetSize() + m_NormalMatrices->GetSize() + FRAMES_IN_FLIGHT * m_Frames[0].pixels->GetSize();
}

} // namespace metagfx
