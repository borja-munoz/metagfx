// ============================================================================
// src/renderer/RayTracingScene.cpp
// ============================================================================
#include "metagfx/renderer/RayTracingScene.h"

#include "metagfx/core/Logger.h"
#include "metagfx/rhi/AccelerationStructure.h"
#include "metagfx/rhi/Buffer.h"
#include "metagfx/rhi/CommandBuffer.h"
#include "metagfx/rhi/GraphicsDevice.h"
#include "metagfx/scene/Mesh.h"
#include "metagfx/scene/SceneBVH.h"

#include <cmath>

namespace metagfx {

using namespace rhi;

static_assert(2 * BVH::MAX_DEPTH == 64, "TRACE_STACK_SIZE in trace_bvh.glsl must match");

std::unique_ptr<ComputeRayTracingScene> ComputeRayTracingScene::Create(Ref<GraphicsDevice> device, const SceneBVH& bvh) {
    if (bvh.IsEmpty() || device->GetDeviceInfo().rayTracing == RayTracingSupport::None) return nullptr;

    std::unique_ptr<ComputeRayTracingScene> scene(new ComputeRayTracingScene(device));
    std::vector<BVHNode> nodes;
    std::vector<BVHTriangle> triangles;
    for (const BVH& mesh : bvh.GetMeshes()) {
        const uint32 nodeStart = static_cast<uint32>(nodes.size());
        const uint32 triangleStart = static_cast<uint32>(triangles.size());
        scene->m_RootNodes.push_back(nodeStart);
        for (BVHNode node : mesh.GetNodes()) {
            node.first += node.IsLeaf() ? triangleStart : nodeStart;
            nodes.push_back(node);
        }
        triangles.insert(triangles.end(), mesh.GetTriangles().begin(), mesh.GetTriangles().end());
    }

    const bool uploaded = scene->UploadBuffers({
        { nodes.data(), nodes.size() * sizeof(BVHNode), "BVH mesh nodes", &scene->m_MeshNodes },
        { triangles.data(), triangles.size() * sizeof(BVHTriangle), "BVH triangles", &scene->m_MeshTriangles },
    });
    if (!uploaded || !scene->SetInstances(bvh)) return nullptr;
    return scene;
}

bool ComputeRayTracingScene::SetInstances(const SceneBVH& bvh) {
    if (bvh.IsEmpty() || bvh.GetMeshes().size() != m_RootNodes.size()) return false;

    std::vector<BVHInstance> instances = bvh.GetInstances();
    for (BVHInstance& instance : instances) instance.padding[0] = m_RootNodes[instance.mesh];
    return UploadBuffers({
        { bvh.GetNodes().data(), bvh.GetNodes().size() * sizeof(BVHNode), "BVH instance nodes", &m_InstanceNodes },
        { instances.data(), instances.size() * sizeof(BVHInstance), "BVH instances", &m_Instances },
    });
}

// Into new buffers in GPU memory, which replace the old ones if everything worked
bool ComputeRayTracingScene::UploadBuffers(const std::vector<Upload>& uploads) {
    const uint64 maxSize = m_Device->GetDeviceInfo().maxStorageBufferSize;
    for (const Upload& upload : uploads) {
        if (upload.size > maxSize) {
            METAGFX_ERROR << "Ray tracing: " << upload.name << " need " << upload.size / 1000000
                          << " MB, but the device allows " << maxSize / 1000000 << " MB per buffer";
            return false;
        }
    }

    std::vector<Ref<Buffer>> staging, buffers;
    auto cmd = m_Device->CreateCommandBuffer();
    cmd->Begin();
    for (const Upload& upload : uploads) {
        BufferDesc desc{};
        desc.size = upload.size;
        desc.debugName = upload.name;
        desc.usage = BufferUsage::TransferSrc;
        desc.memoryUsage = MemoryUsage::CPUToGPU;
        staging.push_back(m_Device->CreateBuffer(desc));
        staging.back()->CopyData(upload.data, upload.size);

        desc.usage = BufferUsage::Storage | BufferUsage::TransferDst;
        desc.memoryUsage = MemoryUsage::GPUOnly;
        buffers.push_back(m_Device->CreateBuffer(desc));
        cmd->CopyBuffer(staging.back(), buffers.back(), upload.size);
        cmd->BufferMemoryBarrier(buffers.back(), BufferAccess::CopyWrite, BufferAccess::ComputeRead);
    }
    cmd->End();
    m_Device->SubmitAndWait(cmd);

    for (size_t i = 0; i < uploads.size(); ++i) *uploads[i].buffer = buffers[i];
    return true;
}

std::vector<DescriptorBindingDesc> ComputeRayTracingScene::GetBindings() const {
    std::vector<DescriptorBindingDesc> bindings;
    for (const auto& buffer : { m_MeshNodes, m_MeshTriangles, m_InstanceNodes, m_Instances }) {
        const uint32 binding = static_cast<uint32>(bindings.size());
        bindings.push_back({ binding, DescriptorType::StorageBuffer, ShaderStage::Compute, buffer, nullptr, nullptr });
    }
    return bindings;
}

uint64 ComputeRayTracingScene::GetMemory() const {
    return m_MeshNodes->GetSize() + m_MeshTriangles->GetSize() + m_InstanceNodes->GetSize() + m_Instances->GetSize();
}

namespace {

bool CanBeInverted(const glm::mat4& transform) {
    const glm::mat4 inverse = glm::inverse(transform);
    for (int column = 0; column < 4; ++column) {
        for (int row = 0; row < 4; ++row) {
            if (!std::isfinite(transform[column][row]) || !std::isfinite(inverse[column][row])) return false;
        }
    }
    return true;
}

} // namespace

std::unique_ptr<HardwareRayTracingScene> HardwareRayTracingScene::Create(Ref<GraphicsDevice> device,
                                                                         const std::vector<MeshBuffers>& meshes,
                                                                         const std::vector<glm::mat4>& transforms) {
    if (device->GetDeviceInfo().rayTracing != RayTracingSupport::Hardware) return nullptr;

    // Meshes that are left out keep their place with a triangle that no ray can hit, so the
    // geometry index is always the mesh
    AccelerationStructureGeometry nothing;
    const std::vector<Vertex> noVertices(3);
    const uint32 noIndices[3] = {};
    BufferDesc bufferDesc{};
    bufferDesc.usage = BufferUsage::AccelerationStructureInput;
    bufferDesc.memoryUsage = MemoryUsage::CPUToGPU;
    bufferDesc.size = noVertices.size() * sizeof(Vertex);
    nothing.vertexBuffer = device->CreateBuffer(bufferDesc);
    nothing.vertexBuffer->CopyData(noVertices.data(), bufferDesc.size);
    nothing.vertexStride = sizeof(Vertex);
    nothing.vertexCount = 3;
    bufferDesc.size = sizeof(noIndices);
    nothing.indexBuffer = device->CreateBuffer(bufferDesc);
    nothing.indexBuffer->CopyData(noIndices, bufferDesc.size);
    nothing.indexCount = 3;

    static_assert(offsetof(Vertex, position) == 0);
    AccelerationStructureDesc desc;
    desc.debugName = "Ray tracing model";
    bool isEmpty = true;
    for (const MeshBuffers& mesh : meshes) {
        AccelerationStructureGeometry geometry = nothing;
        if (mesh.indexCount >= 3) {
            geometry.vertexBuffer = mesh.vertices;
            geometry.vertexCount = mesh.vertexCount;
            geometry.indexBuffer = mesh.indices;
            geometry.indexCount = mesh.indexCount;
            isEmpty = false;
        }
        desc.geometries.push_back(geometry);
    }
    if (isEmpty) return nullptr;

    std::unique_ptr<HardwareRayTracingScene> scene(new HardwareRayTracingScene(device));
    scene->m_Model = device->CreateAccelerationStructure(desc);
    if (!scene->m_Model) return nullptr;

    auto cmd = device->CreateCommandBuffer();
    cmd->Begin();
    cmd->BuildAccelerationStructure(scene->m_Model);
    cmd->End();
    device->SubmitAndWait(cmd);
    if (!scene->SetTransforms(transforms)) return nullptr;
    return scene;
}

bool HardwareRayTracingScene::SetTransforms(const std::vector<glm::mat4>& transforms) {
    std::vector<AccelerationStructureInstance> instances;
    for (uint32 i = 0; i < transforms.size(); ++i) {
        if (!CanBeInverted(transforms[i])) continue;
        AccelerationStructureInstance instance;
        instance.transform = transforms[i];
        instance.bottomLevel = m_Model;
        instance.customIndex = i;
        instances.push_back(instance);
    }
    if (instances.empty()) return false;

    AccelerationStructureDesc desc;
    desc.level = AccelerationStructureLevel::Top;
    desc.maxInstanceCount = static_cast<uint32>(instances.size());
    desc.debugName = "Ray tracing instances";
    auto structure = m_Device->CreateAccelerationStructure(desc);
    if (!structure) return false;

    auto cmd = m_Device->CreateCommandBuffer();
    cmd->Begin();
    cmd->BuildAccelerationStructure(structure, instances);
    cmd->End();
    m_Device->SubmitAndWait(cmd);
    m_Instances = structure;
    return true;
}

std::vector<DescriptorBindingDesc> HardwareRayTracingScene::GetBindings() const {
    return { { 0, DescriptorType::AccelerationStructure, ShaderStage::Compute, nullptr, nullptr, nullptr, m_Instances } };
}

uint64 HardwareRayTracingScene::GetMemory() const {
    return m_Model->GetSize() + m_Instances->GetSize();
}

} // namespace metagfx
