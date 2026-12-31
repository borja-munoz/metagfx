// ============================================================================
// src/renderer/RayTracingScene.cpp
// ============================================================================
#include "metagfx/renderer/RayTracingScene.h"

#include "metagfx/core/Logger.h"
#include "metagfx/rhi/Buffer.h"
#include "metagfx/rhi/CommandBuffer.h"
#include "metagfx/rhi/GraphicsDevice.h"
#include "metagfx/scene/SceneBVH.h"

namespace metagfx {

using namespace rhi;

static_assert(2 * BVH::MAX_DEPTH == 64, "TRACE_STACK_SIZE in trace_bvh.glsl must match");

std::unique_ptr<RayTracingScene> RayTracingScene::Create(Ref<GraphicsDevice> device, const SceneBVH& bvh) {
    if (bvh.IsEmpty() || device->GetDeviceInfo().rayTracing == RayTracingSupport::None) return nullptr;

    std::unique_ptr<RayTracingScene> scene(new RayTracingScene(device));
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

bool RayTracingScene::SetInstances(const SceneBVH& bvh) {
    if (bvh.IsEmpty() || bvh.GetMeshes().size() != m_RootNodes.size()) return false;

    std::vector<BVHInstance> instances = bvh.GetInstances();
    for (BVHInstance& instance : instances) instance.padding[0] = m_RootNodes[instance.mesh];
    return UploadBuffers({
        { bvh.GetNodes().data(), bvh.GetNodes().size() * sizeof(BVHNode), "BVH instance nodes", &m_InstanceNodes },
        { instances.data(), instances.size() * sizeof(BVHInstance), "BVH instances", &m_Instances },
    });
}

// Into new buffers in GPU memory, which replace the old ones if everything worked
bool RayTracingScene::UploadBuffers(const std::vector<Upload>& uploads) {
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

std::vector<DescriptorBindingDesc> RayTracingScene::GetBindings() const {
    std::vector<DescriptorBindingDesc> bindings;
    for (const auto& buffer : { m_MeshNodes, m_MeshTriangles, m_InstanceNodes, m_Instances }) {
        const uint32 binding = static_cast<uint32>(bindings.size());
        bindings.push_back({ binding, DescriptorType::StorageBuffer, ShaderStage::Compute, buffer, nullptr, nullptr });
    }
    return bindings;
}

uint64 RayTracingScene::GetMemory() const {
    return m_MeshNodes->GetSize() + m_MeshTriangles->GetSize() + m_InstanceNodes->GetSize() + m_Instances->GetSize();
}

} // namespace metagfx
