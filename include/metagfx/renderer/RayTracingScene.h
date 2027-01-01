// ============================================================================
// include/metagfx/renderer/RayTracingScene.h
// A model that shaders can trace rays through, for those that include trace.glsl
// ============================================================================
#pragma once

#include "metagfx/core/Types.h"
#include "metagfx/rhi/Types.h"

#include <glm/glm.hpp>
#include <memory>
#include <vector>

namespace metagfx {

class SceneBVH;

namespace rhi {
class AccelerationStructure;
class Buffer;
class GraphicsDevice;
}

// Shaders have one version for each path, and both give the same results.
// Creating and changing a scene waits for the GPU, so it must not be done while recording a frame.
class RayTracingScene {
public:
    static constexpr uint32 BINDING_COUNT = 4;  // Reserved in every shader, starting at TRACE_BINDING

    virtual ~RayTracingScene() = default;

    virtual rhi::RayTracingSupport GetPath() const = 0;

    // For a descriptor set of a compute or fragment shader, starting at its TRACE_BINDING.
    // New ones after moving the instances.
    virtual std::vector<rhi::DescriptorBindingDesc> GetBindings(rhi::ShaderStage stage, uint32 firstBinding) const = 0;

    virtual uint64 GetMemory() const = 0;  // Bytes on the GPU
};

// Compute shaders traverse a SceneBVH in storage buffers
class ComputeRayTracingScene : public RayTracingScene {
public:
    // Uploads the BVH, which is not needed afterwards. Null if it is empty or too large for the device.
    static std::unique_ptr<ComputeRayTracingScene> Create(Ref<rhi::GraphicsDevice> device, const SceneBVH& bvh);

    // Uploads only the instances, after SceneBVH::SetTransforms(). On failure, nothing changes.
    bool SetInstances(const SceneBVH& bvh);

    rhi::RayTracingSupport GetPath() const override { return rhi::RayTracingSupport::Compute; }
    std::vector<rhi::DescriptorBindingDesc> GetBindings(rhi::ShaderStage stage, uint32 firstBinding) const override;
    uint64 GetMemory() const override;

private:
    explicit ComputeRayTracingScene(Ref<rhi::GraphicsDevice> device) : m_Device(std::move(device)) {}

    Ref<rhi::GraphicsDevice> m_Device;
    Ref<rhi::Buffer> m_MeshNodes;  // Of all meshes, with indices into the whole buffers
    Ref<rhi::Buffer> m_MeshTriangles;
    Ref<rhi::Buffer> m_InstanceNodes;
    Ref<rhi::Buffer> m_Instances;
    std::vector<uint32> m_RootNodes;  // Of each mesh
};

// Hardware ray tracing. The bottom level holds the whole model: the meshes that block light, and the others.
class HardwareRayTracingScene : public RayTracingScene {
public:
    // Vertices as in Mesh, and 32-bit indices. Both buffers need BufferUsage::AccelerationStructureInput.
    struct MeshBuffers {
        Ref<rhi::Buffer> vertices;
        uint32 vertexCount = 0;
        Ref<rhi::Buffer> indices;
        uint32 indexCount = 0;  // 0 leaves the mesh out
        bool blocksLight = true;  // traceShadow() passes through the others
    };

    // Each transform places a copy of the whole model. Null if there is nothing to trace, or if the
    // device has no hardware ray tracing.
    static std::unique_ptr<HardwareRayTracingScene> Create(Ref<rhi::GraphicsDevice> device,
                                                           const std::vector<MeshBuffers>& meshes,
                                                           const std::vector<glm::mat4>& transforms = { glm::mat4(1.0f) });

    // Moves or changes the copies. Those whose transform cannot be inverted are left out. On
    // failure, nothing changes.
    bool SetTransforms(const std::vector<glm::mat4>& transforms);

    rhi::RayTracingSupport GetPath() const override { return rhi::RayTracingSupport::Hardware; }
    std::vector<rhi::DescriptorBindingDesc> GetBindings(rhi::ShaderStage stage, uint32 firstBinding) const override;
    uint64 GetMemory() const override;

private:
    explicit HardwareRayTracingScene(Ref<rhi::GraphicsDevice> device) : m_Device(std::move(device)) {}

    Ref<rhi::GraphicsDevice> m_Device;
    // Each with one geometry per mesh, so that the geometry index is the mesh. Null if it would be empty.
    Ref<rhi::AccelerationStructure> m_LightBlockers;
    Ref<rhi::AccelerationStructure> m_Others;
    Ref<rhi::AccelerationStructure> m_Instances;
};

} // namespace metagfx
