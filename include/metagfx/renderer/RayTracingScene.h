// ============================================================================
// include/metagfx/renderer/RayTracingScene.h
// A SceneBVH in GPU buffers, for shaders that include trace_bvh.glsl
// ============================================================================
#pragma once

#include "metagfx/core/Types.h"
#include "metagfx/rhi/Types.h"

#include <memory>
#include <vector>

namespace metagfx {

class SceneBVH;

namespace rhi {
class Buffer;
class GraphicsDevice;
}

class RayTracingScene {
public:
    static constexpr uint32 BINDING_COUNT = 4;  // The first ones of the shader

    // Uploads the BVH, which is not needed afterwards. Null if it is empty or too large for the
    // device. Waits for the GPU, so it must not be called while recording a frame.
    static std::unique_ptr<RayTracingScene> Create(Ref<rhi::GraphicsDevice> device, const SceneBVH& bvh);

    // Uploads only the instances, after SceneBVH::SetTransforms(). They get new buffers, so
    // descriptor sets have to be created again. On failure, nothing changes.
    bool SetInstances(const SceneBVH& bvh);

    // For a descriptor set of a compute shader
    std::vector<rhi::DescriptorBindingDesc> GetBindings() const;

    uint64 GetMemory() const;  // Bytes on the GPU

private:
    struct Upload {
        const void* data;
        uint64 size;
        const char* name;
        Ref<rhi::Buffer>* buffer;
    };

    explicit RayTracingScene(Ref<rhi::GraphicsDevice> device) : m_Device(std::move(device)) {}
    bool UploadBuffers(const std::vector<Upload>& uploads);

    Ref<rhi::GraphicsDevice> m_Device;
    Ref<rhi::Buffer> m_MeshNodes;  // Of all meshes, with indices into the whole buffers
    Ref<rhi::Buffer> m_MeshTriangles;
    Ref<rhi::Buffer> m_InstanceNodes;
    Ref<rhi::Buffer> m_Instances;
    std::vector<uint32> m_RootNodes;  // Of each mesh
};

} // namespace metagfx
