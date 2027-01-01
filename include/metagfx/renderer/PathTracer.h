// ============================================================================
// include/metagfx/renderer/PathTracer.h
// Global illumination on the CPU, as the reference for the GPU. Uses the shader code in src/renderer/path.
// ============================================================================
#pragma once

#include "metagfx/core/Types.h"
#include "metagfx/scene/Light.h"
#include "metagfx/scene/SceneBVH.h"

#include <glm/glm.hpp>
#include <functional>
#include <memory>
#include <vector>

namespace metagfx {

class Camera;
class Material;
class SkyLight;

struct PathTracerSettings {
    uint32 width = 0, height = 0;
    uint32 samples = 64;  // Per pixel
    uint32 maxBounces = 64;  // 0 = only what glows, 1 = direct light
    bool exactGlass = false;  // Otherwise light does not bend on its way from a light to other surfaces. Much noisier.
    // How light is found. All give the same average, so tests can compare them.
    enum class Strategy { Both, OnlyLights, OnlySurfaces } strategy = Strategy::Both;
    uint32 threads = 0;  // 0 = all cores. The image is the same with any number.
};

// Besides the meshes that glow
struct PathTracerLighting {
    std::vector<LightData> lights;  // Area lights are ignored, since they stand for meshes
    std::vector<LightShape> shapes;  // One per light
    Ref<const SkyLight> sky;
};

class PathTracer {
public:
    // blocksLight must be false for the meshes of glass.
    // The meshes and transforms have to be those that the BVH was made from, and all have to outlive the path
    // tracer. materials has one per mesh, and null stands for the default material.
    PathTracer(const SceneBVH& bvh, const std::vector<SceneBVH::MeshView>& meshes,
               const std::vector<const Material*>& materials, const std::vector<glm::mat4>& transforms,
               const PathTracerLighting& lighting = {});
    ~PathTracer();

    // Linear colors, first row first. progress gets the finished part, from 0 to 1, on the calling thread.
    std::vector<glm::vec3> Render(const Camera& camera, const PathTracerSettings& settings,
                                  const std::function<void(float)>& progress = {}) const;

private:
    struct Scene;
    std::unique_ptr<Scene> m_Scene;
};

} // namespace metagfx
