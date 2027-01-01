// ============================================================================
// src/renderer/PathTracer.cpp
// ============================================================================
#include "metagfx/renderer/PathTracer.h"
#include "metagfx/core/Logger.h"
#include "metagfx/scene/Camera.h"
#include "metagfx/scene/Material.h"
#include "metagfx/scene/Mesh.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <thread>

namespace metagfx {

namespace shader {

using namespace glm;

// What path.glsl needs from its includer, and the files themselves. Their functions become members, so that
// they can reach the scene.
struct Kernel {
    struct Ray {
        vec3 origin;
        float tMin;
        vec3 direction;
        float tMax;
    };
    using Hit = SceneRayHit;
    struct Surface {
        vec3 position;
        vec3 normal;
        vec3 geometricNormal;
        vec3 albedo;
        vec3 emission;
    };

#include "path/sampling.glsl"
#include "path/bsdf.glsl"
#include "path/path.glsl"

    const SceneBVH& bvh;
    const std::vector<SceneBVH::MeshView>& meshes;
    const std::vector<const Material*>& materials;
    const std::vector<LightTriangle>& lights;

    static metagfx::Ray ToSceneRay(const Ray& ray) { return { ray.origin, ray.direction, ray.tMin, ray.tMax }; }
    bool traceClosest(const Ray& ray, Hit& hit) const { return bvh.Intersect(ToSceneRay(ray), hit); }
    bool traceAny(const Ray& ray) const { return bvh.Occluded(ToSceneRay(ray)); }

    uint lightTriangleCount() const { return static_cast<uint>(lights.size()); }
    const LightTriangle& lightTriangle(uint index) const { return lights[index]; }

    Surface getSurface(const Ray& ray, const Hit& hit) const {
        const SurfacePoint point = bvh.GetSurface(hit, meshes[hit.mesh]);
        const Material& material = *materials[hit.mesh];

        Surface surface;
        surface.position = point.position;
        surface.geometricNormal = dot(point.geometricNormal, ray.direction) > 0.0f ? -point.geometricNormal
                                                                                   : point.geometricNormal;
        surface.normal = dot(surface.geometricNormal, point.normal) >= 0.0f ? point.normal : -point.normal;
        surface.albedo = material.GetAlbedo();
        const bool shines = material.GlowsOnBothSides() || dot(point.normal, surface.geometricNormal) > 0.0f;
        surface.emission = shines ? material.GetEmissiveFactor() : vec3(0.0f);
        return surface;
    }
};

} // namespace shader

using shader::Kernel;

struct PathTracer::Scene {
    const SceneBVH& bvh;
    std::vector<SceneBVH::MeshView> meshes;
    std::vector<const Material*> materials;
    std::vector<Kernel::LightTriangle> lights;
    Material defaultMaterial;
};

namespace {

constexpr uint32 TILE_SIZE = 16;

// Every triangle that glows, in every copy of the model
std::vector<Kernel::LightTriangle> FindLights(const std::vector<SceneBVH::MeshView>& meshes,
                                              const std::vector<const Material*>& materials,
                                              const std::vector<glm::mat4>& transforms) {
    std::vector<Kernel::LightTriangle> lights;
    double total = 0.0;
    std::vector<double> sums;
    for (const glm::mat4& transform : transforms) {
        const glm::mat3 linear(transform);
        if (glm::determinant(linear) == 0.0f) continue;  // Not in the BVH either
        const glm::mat3 normalMatrix = glm::transpose(glm::inverse(linear));

        for (size_t mesh = 0; mesh < meshes.size(); ++mesh) {
            const glm::vec3& radiance = materials[mesh]->GetEmissiveFactor();
            const float brightness = glm::dot(radiance, glm::vec3(0.2126f, 0.7152f, 0.0722f));
            if (brightness <= 0.0f) continue;

            const auto& [vertices, indices, blocksLight] = meshes[mesh];
            for (size_t i = 0; i + 2 < indices.size(); i += 3) {
                if (std::max({ indices[i], indices[i + 1], indices[i + 2] }) >= vertices.size()) continue;
                const Vertex &a = vertices[indices[i]], &b = vertices[indices[i + 1]], &c = vertices[indices[i + 2]];
                Kernel::LightTriangle light{};
                light.corner = glm::vec3(transform * glm::vec4(a.position, 1.0f));
                light.edgeU = linear * (b.position - a.position);
                light.edgeV = linear * (c.position - a.position);
                const float area = 0.5f * glm::length(glm::cross(light.edgeU, light.edgeV));
                if (!std::isfinite(area) || area <= 0.0f) continue;

                // The vertex normals tell which side shines
                light.normal = glm::normalize(normalMatrix * glm::cross(b.position - a.position, c.position - a.position));
                if (glm::dot(normalMatrix * (a.normal + b.normal + c.normal), light.normal) < 0.0f) light.normal = -light.normal;
                light.twoSided = materials[mesh]->GlowsOnBothSides();
                light.radiance = radiance;
                light.density = brightness;  // Divided by the total below
                lights.push_back(light);
                total += static_cast<double>(brightness) * area;
                sums.push_back(total);
            }
        }
    }
    for (size_t i = 0; i < lights.size(); ++i) {
        lights[i].density = static_cast<float>(lights[i].density / total);
        lights[i].cumulative = static_cast<float>(sums[i] / total);
    }
    return lights;
}

} // namespace

PathTracer::PathTracer(const SceneBVH& bvh, const std::vector<SceneBVH::MeshView>& meshes,
                       const std::vector<const Material*>& materials, const std::vector<glm::mat4>& transforms)
    : m_Scene(new Scene{ bvh, meshes, materials, {}, {} }) {
    m_Scene->materials.resize(meshes.size(), nullptr);
    for (const Material*& material : m_Scene->materials) {
        if (!material) material = &m_Scene->defaultMaterial;
    }
    m_Scene->lights = FindLights(m_Scene->meshes, m_Scene->materials, transforms);
}

PathTracer::~PathTracer() = default;

std::vector<glm::vec3> PathTracer::Render(const Camera& camera, const PathTracerSettings& settings,
                                          const std::function<void(float)>& progress) const {
    const uint32 width = settings.width, height = settings.height;
    std::vector<glm::vec3> image(static_cast<size_t>(width) * height, glm::vec3(0.0f));
    const uint32 columns = (width + TILE_SIZE - 1) / TILE_SIZE, rows = (height + TILE_SIZE - 1) / TILE_SIZE;
    const uint32 tiles = columns * rows;

    std::atomic<uint32> next{ 0 }, finished{ 0 };
    std::atomic<uint64> invalid{ 0 };
    const auto work = [&](bool report) {
        Kernel kernel{ .bvh = m_Scene->bvh, .meshes = m_Scene->meshes, .materials = m_Scene->materials, .lights = m_Scene->lights };
        for (uint32 tile = next++; tile < tiles; tile = next++) {
            const uint32 left = tile % columns * TILE_SIZE, top = tile / columns * TILE_SIZE;
            for (uint32 y = top; y < std::min(top + TILE_SIZE, height); ++y) {
                for (uint32 x = left; x < std::min(left + TILE_SIZE, width); ++x) {
                    glm::dvec3 sum(0.0);
                    for (uint32 sample = 0; sample < settings.samples; ++sample) {
                        glm::uint state = kernel.randomSeed(glm::uvec2(x, y), sample);
                        const float offsetX = kernel.randomFloat(state), offsetY = kernel.randomFloat(state);
                        const Ray ray = camera.GetRay({ (static_cast<float>(x) + offsetX) / static_cast<float>(width),
                                                        (static_cast<float>(y) + offsetY) / static_cast<float>(height) });
                        const glm::vec3 color = kernel.tracePath({ ray.origin, 0.0f, ray.direction, kernel.PATH_FAR },
                                                                 settings.maxBounces, state);
                        if (std::isfinite(color.x + color.y + color.z)) sum += color;
                        else ++invalid;
                    }
                    image[static_cast<size_t>(y) * width + x] = glm::vec3(sum / static_cast<double>(std::max(settings.samples, 1u)));
                }
            }
            const uint32 done = ++finished;
            if (report && progress) progress(static_cast<float>(done) / static_cast<float>(tiles));
        }
    };

    const uint32 threadCount = settings.threads > 0 ? settings.threads : std::max(std::thread::hardware_concurrency(), 1u);
    std::vector<std::thread> threads;
    for (uint32 i = 1; i < std::min(threadCount, tiles); ++i) threads.emplace_back(work, false);
    work(true);
    for (std::thread& thread : threads) thread.join();

    if (invalid > 0) METAGFX_WARN << "Path tracer: left out " << invalid << " samples that were not finite";
    return image;
}

} // namespace metagfx
