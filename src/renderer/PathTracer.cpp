// ============================================================================
// src/renderer/PathTracer.cpp
// ============================================================================
#include "metagfx/renderer/PathTracer.h"
#include "metagfx/core/Logger.h"
#include "metagfx/renderer/HitSurface.h"
#include "metagfx/renderer/SkyLight.h"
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
    using SkyTexel = metagfx::SkyTexel;
    using LightData = metagfx::LightData;
    using LightShape = metagfx::LightShape;
    static constexpr int LIGHT_TYPE_DIRECTIONAL = static_cast<int>(LightType::Directional);
    static constexpr int LIGHT_TYPE_SPOT = static_cast<int>(LightType::Spot);
    struct Surface {
        vec3 position;
        vec3 normal;
        vec3 geometricNormal;
        vec3 albedo;
        float roughness;
        float metallic;
        float specular;
        vec3 emission;
        float lightDensity;
        bool mirror;
        bool glass;
        float eta;
        bool thin;
        bool outside;
    };

#include "path/sampling.glsl"
#include "path/bsdf.glsl"
#include "path/lights.glsl"
#include "path/path.glsl"

    // Where a light comes from
    struct LightSource {
        uint mesh;
        uint triangle;
    };

    const SceneBVH& bvh;
    const std::vector<SceneBVH::MeshView>& meshes;
    const std::vector<const Material*>& materials;
    const std::vector<LightTriangle>& lights;
    const std::vector<LightSource>& sources;  // Of each light
    const std::vector<float>& lightDensities;  // Of each mesh
    const PathTracerLighting& lighting;

    static metagfx::Ray ToSceneRay(const Ray& ray) { return { ray.origin, ray.direction, ray.tMin, ray.tMax }; }
    bool traceClosest(const Ray& ray, Hit& hit) const { return bvh.Intersect(ToSceneRay(ray), hit); }
    bool traceShadow(const Ray& ray) const { return bvh.Shadowed(ToSceneRay(ray)); }
    bool traceAny(const Ray& ray) const { return bvh.Occluded(ToSceneRay(ray)); }

    uint lightTriangleCount() const { return static_cast<uint>(lights.size()); }
    const LightTriangle& lightTriangle(uint index) const { return lights[index]; }

    uint skySize() const { return lighting.sky ? lighting.sky->GetSize() : 0; }
    const SkyTexel& skyTexel(uint index) const { return lighting.sky->GetTexels()[index]; }
    const mat3& skyFromWorld() const { return lighting.sky->GetWorldToLight(); }
    const mat3& worldFromSky() const { return lighting.sky->GetLightToWorld(); }

    uint smallLightCount() const { return static_cast<uint>(lighting.lights.size()); }
    const LightData& smallLight(uint index) const { return lighting.lights[index]; }
    const LightShape& smallLightShape(uint index) const { return lighting.shapes[index]; }

    vec3 lightRadiance(uint index, const vec2& weights) const {
        const auto [mesh, triangle] = sources[index];
        const Image* image = materials[mesh]->GetMap(MaterialTextureFlags::HasEmissiveMap).image.get();
        if (!image) return lights[index].radiance;
        const uint32* corner = &meshes[mesh].indices[3 * static_cast<size_t>(triangle)];
        const std::vector<Vertex>& vertices = meshes[mesh].vertices;
        const vec2 texCoord = (1.0f - weights.x - weights.y) * vertices[corner[0]].texCoord + weights.x * vertices[corner[1]].texCoord +
                              weights.y * vertices[corner[2]].texCoord;
        return materials[mesh]->GetEmissiveFactor() * SampleImage(*image, texCoord);
    }

    Surface getSurface(const Ray& ray, const Hit& hit) const {
        const Material& material = *materials[hit.mesh];
        const HitSurface found = GetHitSurface(bvh, hit, meshes[hit.mesh], material, ray.direction);
        Surface surface;
        surface.position = found.position;
        surface.normal = found.normal;
        surface.geometricNormal = found.geometricNormal;
        surface.albedo = found.albedo;
        surface.roughness = found.roughness;
        surface.metallic = found.metallic;
        surface.specular = found.specular;
        surface.emission = found.front || material.GlowsOnBothSides() ? found.emission : vec3(0.0f);
        surface.lightDensity = lightDensities[hit.mesh];
        surface.mirror = material.IsMirror();
        surface.glass = material.IsTransmissive();
        surface.eta = material.GetIndexOfRefraction();
        surface.thin = material.IsThin();
        surface.outside = found.front;
        return surface;
    }
};

} // namespace shader

using shader::Kernel;

struct PathTracer::Scene {
    const SceneBVH& bvh;
    std::vector<SceneBVH::MeshView> meshes;
    std::vector<const Material*> materials;
    PathTracerLighting lighting;
    Material defaultMaterial;

    std::vector<Kernel::LightTriangle> lights;
    std::vector<Kernel::LightSource> sources;
    std::vector<float> lightDensities;

    void FindLights(const std::vector<glm::mat4>& transforms);
};

namespace {

constexpr uint32 TILE_SIZE = 16;

// The average over the whole image, if the glow has a texture. Where a triangle is in it does not matter: this only
// decides how often it is chosen.
glm::vec3 AverageRadiance(const Material& material) {
    const Image* image = material.GetMap(MaterialTextureFlags::HasEmissiveMap).image.get();
    if (!image || material.GetEmissiveFactor() == glm::vec3(0.0f)) return material.GetEmissiveFactor();
    glm::dvec3 sum(0.0);
    for (uint32 y = 0; y < image->height; ++y) {
        for (uint32 x = 0; x < image->width; ++x) {
            sum += SampleImage(*image, (glm::vec2(x, y) + 0.5f) / glm::vec2(image->width, image->height));
        }
    }
    return material.GetEmissiveFactor() * glm::vec3(sum / (static_cast<double>(image->width) * image->height));
}

} // namespace

// Every triangle that glows, in every copy of the model
void PathTracer::Scene::FindLights(const std::vector<glm::mat4>& transforms) {
    std::vector<glm::vec3> radiances;
    for (const Material* material : materials) {
        radiances.push_back(AverageRadiance(*material));
        lightDensities.push_back(glm::dot(radiances.back(), glm::vec3(0.2126f, 0.7152f, 0.0722f)));  // Divided by the total below
    }

    double total = 0.0;
    std::vector<double> sums;
    for (const glm::mat4& transform : transforms) {
        const glm::mat3 linear(transform);
        if (glm::determinant(linear) == 0.0f) continue;  // Not in the BVH either
        const glm::mat3 normalMatrix = glm::transpose(glm::inverse(linear));

        for (size_t mesh = 0; mesh < meshes.size(); ++mesh) {
            if (lightDensities[mesh] <= 0.0f) continue;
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
                light.radiance = radiances[mesh];
                lights.push_back(light);
                sources.push_back({ static_cast<uint32>(mesh), static_cast<uint32>(i / 3) });
                total += static_cast<double>(lightDensities[mesh]) * area;
                sums.push_back(total);
            }
        }
    }
    for (float& density : lightDensities) density = total > 0.0 ? static_cast<float>(density / total) : 0.0f;
    for (size_t i = 0; i < lights.size(); ++i) {
        lights[i].density = lightDensities[sources[i].mesh];
        lights[i].cumulative = static_cast<float>(sums[i] / total);
    }
}

PathTracer::PathTracer(const SceneBVH& bvh, const std::vector<SceneBVH::MeshView>& meshes,
                       const std::vector<const Material*>& materials, const std::vector<glm::mat4>& transforms,
                       const PathTracerLighting& lighting)
    : m_Scene(new Scene{ .bvh = bvh, .meshes = meshes, .materials = materials }) {
    m_Scene->lighting.sky = lighting.sky;
    for (size_t i = 0; i < lighting.lights.size(); ++i) {
        if (lighting.lights[i].positionAndType.w == static_cast<float>(LightType::Area)) continue;
        m_Scene->lighting.lights.push_back(lighting.lights[i]);
        m_Scene->lighting.shapes.push_back(i < lighting.shapes.size() ? lighting.shapes[i] : LightShape{});
    }
    m_Scene->materials.resize(meshes.size(), nullptr);
    for (const Material*& material : m_Scene->materials) {
        if (!material) material = &m_Scene->defaultMaterial;
    }
    m_Scene->FindLights(transforms);
}

PathTracer::~PathTracer() = default;

std::vector<glm::vec3> PathTracer::Render(const Camera& camera, const PathTracerSettings& settings,
                                          const std::function<void(float)>& progress) const {
    const uint32 width = settings.width, height = settings.height;
    std::vector<glm::vec3> image(static_cast<size_t>(width) * height, glm::vec3(0.0f));
    // Only worth the time if there is something to go through
    const bool straightGlass = !settings.exactGlass && std::any_of(m_Scene->materials.begin(), m_Scene->materials.end(),
                                                                   [](const Material* material) { return material->IsTransmissive(); });
    const uint32 columns = (width + TILE_SIZE - 1) / TILE_SIZE, rows = (height + TILE_SIZE - 1) / TILE_SIZE;
    const uint32 tiles = columns * rows;

    std::atomic<uint32> next{ 0 }, finished{ 0 };
    std::atomic<uint64> invalid{ 0 };
    const auto work = [&](bool report) {
        Kernel kernel{ .bvh = m_Scene->bvh, .meshes = m_Scene->meshes, .materials = m_Scene->materials, .lights = m_Scene->lights,
                       .sources = m_Scene->sources, .lightDensities = m_Scene->lightDensities, .lighting = m_Scene->lighting };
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
                                                                 settings.maxBounces, static_cast<uint32>(settings.strategy), straightGlass, state);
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
