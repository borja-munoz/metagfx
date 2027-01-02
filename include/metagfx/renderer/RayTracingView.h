// ============================================================================
// include/metagfx/renderer/RayTracingView.h
// Shows a RayTracingScene as the camera sees it, traced again every frame
// ============================================================================
#pragma once

#include "metagfx/core/Types.h"
#include "metagfx/rhi/Types.h"

#include <glm/glm.hpp>
#include <memory>
#include <vector>

namespace metagfx {

class Camera;
class RayTracingMaterials;
class RayTracingScene;

namespace rhi {
class Buffer;
class CommandBuffer;
class DescriptorSet;
class GraphicsDevice;
class Pipeline;
class Sampler;
class Texture;
}

enum class RayTracingViewMode : uint32 {
    Colors,     // As the rasterizer, always with ray-traced shadows
    Normals,    // In world space, with the colors of the Normals shadow debug mode
    Distance,   // Brighter is closer
    Meshes,
    Instances,
    Albedo,
    Roughness,
    Metallic,
    PathTraced  // Shown by PathTracedView instead of this class
};

// Lights and environment for RayTracingViewMode::Colors. All are needed, also for the other modes.
struct RayTracingLighting {
    Ref<rhi::Buffer> lights;  // LightBuffer
    Ref<rhi::Texture> irradiance, prefiltered, environment;  // Cubemaps
    Ref<rhi::Texture> brdfLUT;
    Ref<rhi::Sampler> sampler;
};

struct RayTracingViewSettings {
    RayTracingViewMode mode = RayTracingViewMode::Colors;
    float distanceScale = 1.0f;  // The distance that is shown as medium gray

    // The rest is for the colors
    float exposure = 1.0f;
    glm::vec3 ambientLight{ 0.0f };  // Used when IBL is off
    bool enableIBL = false;
    float iblIntensity = 1.0f;
    uint32 shadowedLights = 0;  // One bit per light
    uint32 shadowRays = 0;  // Per light with a size, 0 = hard shadows
    float shadowBias = 0.0f;  // World-space distance
    bool showSkybox = false;
    float skyboxLOD = 0.0f;
};

class RayTracingView {
public:
    static constexpr uint32 FRAMES_IN_FLIGHT = 2;

    // For the path of the scene. Waits for the GPU, so it must not be called while recording a frame.
    // Null if the device cannot do it.
    static std::unique_ptr<RayTracingView> Create(Ref<rhi::GraphicsDevice> device, const RayTracingScene& scene,
                                                  const RayTracingMaterials& materials,
                                                  const RayTracingLighting& lighting);

    // After moving the instances of both. No frame may be in flight.
    void SetScene(const RayTracingScene& scene, const RayTracingMaterials& materials);

    // Before recording a frame. Returns false if an image of this size is not possible.
    bool Prepare(uint32 width, uint32 height);

    // Outside of rendering
    void Trace(rhi::CommandBuffer& cmd, uint32 frame, const Camera& camera, const RayTracingViewSettings& settings);

    // While rendering to a target of the size given to Prepare(), with a depth buffer
    void Draw(rhi::CommandBuffer& cmd, uint32 frame);

    uint64 GetMemory() const;  // Bytes on the GPU

private:
    explicit RayTracingView(Ref<rhi::GraphicsDevice> device) : m_Device(std::move(device)) {}
    void CreateDescriptorSets();
    bool CreatePipelines(bool hardware);

    Ref<rhi::GraphicsDevice> m_Device;
    RayTracingLighting m_Lighting;
    std::vector<rhi::DescriptorBindingDesc> m_SceneBindings;  // And those of the materials

    uint32 m_Width = 0, m_Height = 0;
    struct Frame {
        Ref<rhi::Buffer> view, size, pixels;
        Ref<rhi::DescriptorSet> traceSet, drawSet;
    };
    Frame m_Frames[FRAMES_IN_FLIGHT];

    Ref<rhi::Pipeline> m_TracePipeline;
    Ref<rhi::Pipeline> m_DrawPipeline;
};

} // namespace metagfx
