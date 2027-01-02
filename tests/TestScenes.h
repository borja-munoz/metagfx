// ============================================================================
// tests/TestScenes.h
// The same scene for every ray tracing path of a device
// ============================================================================
#pragma once

#include "Test.h"
#include "metagfx/renderer/RayTracingScene.h"
#include "metagfx/rhi/Buffer.h"
#include "metagfx/rhi/GraphicsDevice.h"
#include "metagfx/scene/Mesh.h"
#include "metagfx/scene/SceneBVH.h"

#include <memory>
#include <vector>

namespace metagfx::test {

inline std::vector<std::unique_ptr<RayTracingScene>> MakeScenes(const Ref<rhi::GraphicsDevice>& device, const SceneBVH& bvh,
                                                                const std::vector<SceneBVH::MeshView>& meshes,
                                                                const std::vector<glm::mat4>& transforms) {
    std::vector<std::unique_ptr<RayTracingScene>> scenes;
    scenes.push_back(ComputeRayTracingScene::Create(device, bvh));
    if (device->GetDeviceInfo().rayTracing == rhi::RayTracingSupport::Hardware) {
        std::vector<HardwareRayTracingScene::MeshBuffers> buffers;
        for (const SceneBVH::MeshView& mesh : meshes) {
            rhi::BufferDesc desc{};
            desc.usage = rhi::BufferUsage::AccelerationStructureInput;
            desc.memoryUsage = rhi::MemoryUsage::CPUToGPU;
            desc.size = mesh.vertices.size() * sizeof(Vertex);
            auto vertices = device->CreateBuffer(desc);
            vertices->CopyData(mesh.vertices.data(), desc.size);
            desc.size = mesh.indices.size() * sizeof(uint32);
            auto indices = device->CreateBuffer(desc);
            indices->CopyData(mesh.indices.data(), desc.size);
            buffers.push_back({ vertices, static_cast<uint32>(mesh.vertices.size()), indices,
                                static_cast<uint32>(mesh.indices.size()), mesh.blocksLight });
        }
        scenes.push_back(HardwareRayTracingScene::Create(device, buffers, transforms));
    }
    for (const auto& scene : scenes) CHECK(scene != nullptr);
    std::erase(scenes, nullptr);
    return scenes;
}

} // namespace metagfx::test
