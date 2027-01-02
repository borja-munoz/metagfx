// ============================================================================
// include/metagfx/renderer/RayTracingMaterials.h
// What a shader needs to know about the surfaces that rays hit (surface.glsl)
// ============================================================================
#pragma once

#include "metagfx/core/Types.h"
#include "metagfx/rhi/Types.h"
#include "metagfx/scene/SceneBVH.h"

#include <glm/glm.hpp>
#include <memory>
#include <vector>

namespace metagfx {

class GlowingTriangles;
class Material;
class TexturePages;

namespace rhi {
class Buffer;
class GraphicsDevice;
}

class RayTracingMaterials {
public:
    ~RayTracingMaterials();

    // The meshes and transforms have to be those that the scene was made from. materials has one per
    // mesh, and null stands for the default material. Later changes to them are not seen. Waits for the
    // GPU, so it must not be called while recording a frame. Null if the device cannot do it.
    static std::unique_ptr<RayTracingMaterials> Create(Ref<rhi::GraphicsDevice> device,
                                                       const std::vector<SceneBVH::MeshView>& meshes,
                                                       const std::vector<const Material*>& materials,
                                                       const std::vector<glm::mat4>& transforms);

    // After moving the instances of the scene. Descriptor sets need the new bindings.
    bool SetTransforms(const std::vector<glm::mat4>& transforms);

    // For path_scene.glsl: also store the triangles that glow. Takes what Create() did. Descriptor sets need the new
    // bindings. Waits for the GPU. Returns false, without changing anything, if there are too many for the device.
    bool AddLights(const std::vector<SceneBVH::MeshView>& meshes, const std::vector<const Material*>& materials);

    static constexpr uint32 BINDING_COUNT = 6;
    // For surface.glsl, where first is SURFACE_BINDING
    std::vector<rhi::DescriptorBindingDesc> GetBindings(rhi::ShaderStage stages, uint32 first) const;

    bool HasLights() const { return m_Lights != nullptr; }  // After AddLights(), also if nothing glows
    bool HasGlass() const { return m_HasGlass; }
    uint64 GetMemory() const;  // Bytes on the GPU

private:
    explicit RayTracingMaterials(Ref<rhi::GraphicsDevice> device);
    bool UploadRecords(const GlowingTriangles* lights);

    Ref<rhi::GraphicsDevice> m_Device;
    Ref<rhi::Buffer> m_Triangles;
    Ref<rhi::Buffer> m_Records;  // Instances, materials and lights
    std::vector<glm::uvec4> m_MaterialRecords;
    std::vector<glm::mat4> m_Transforms;
    bool m_HasGlass = false;
    std::unique_ptr<GlowingTriangles> m_Lights;  // Null without AddLights()
    std::shared_ptr<const TexturePages> m_Pages;
};

} // namespace metagfx
