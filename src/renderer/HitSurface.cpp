// ============================================================================
// src/renderer/HitSurface.cpp
// ============================================================================
#include "metagfx/renderer/HitSurface.h"
#include "metagfx/scene/Material.h"
#include "metagfx/scene/Mesh.h"

#include <array>
#include <cmath>

namespace metagfx {

namespace {

std::array<float, 256> MakeLinearTable() {
    std::array<float, 256> table{};
    for (size_t i = 0; i < table.size(); ++i) {
        const float value = static_cast<float>(i) / 255.0f;
        table[i] = value <= 0.04045f ? value / 12.92f : std::pow((value + 0.055f) / 1.055f, 2.4f);
    }
    return table;
}

glm::vec3 GetTexel(const Image& image, uint32 x, uint32 y) {
    static const std::array<float, 256> LINEAR = MakeLinearTable();
    const uint8* texel = &image.pixels[4 * (static_cast<size_t>(y) * image.width + x)];
    if (image.srgb) return { LINEAR[texel[0]], LINEAR[texel[1]], LINEAR[texel[2]] };
    return glm::vec3(texel[0], texel[1], texel[2]) / 255.0f;
}

// Red points to the right in the image, where u grows. Green points up, where v gets smaller.
glm::vec3 ApplyNormalMap(const glm::vec3& mapped, const glm::vec3& normal, const glm::mat3& transform, const SceneBVH::MeshView& mesh,
                         uint32 triangle) {
    const uint32* corner = &mesh.indices[3 * static_cast<size_t>(triangle)];
    const Vertex &a = mesh.vertices[corner[0]], &b = mesh.vertices[corner[1]], &c = mesh.vertices[corner[2]];
    const glm::vec3 ab = transform * (b.position - a.position), ac = transform * (c.position - a.position);
    const glm::vec2 uvAB = b.texCoord - a.texCoord, uvAC = c.texCoord - a.texCoord;
    const float area = uvAB.x * uvAC.y - uvAB.y * uvAC.x;
    const float sign = area < 0.0f ? -1.0f : 1.0f;
    const glm::vec3 right = sign * (ab * uvAC.y - ac * uvAB.y);
    const glm::vec3 up = sign * (ab * uvAC.x - ac * uvAB.x);
    const float length = glm::length(right);
    if (area == 0.0f || !std::isfinite(area) || !std::isfinite(length) || length <= 0.0f) return normal;

    const glm::vec3 tangent = right / length;
    glm::vec3 bitangent = glm::normalize(glm::cross(normal, tangent));
    if (glm::dot(bitangent, up) < 0.0f) bitangent = -bitangent;
    const glm::vec3 result = glm::normalize(glm::mat3(tangent, bitangent, normal) * (2.0f * mapped - 1.0f));
    return std::isfinite(result.x + result.y + result.z) ? result : normal;
}

} // namespace

glm::vec3 SampleImage(const Image& image, const glm::vec2& texCoord) {
    const glm::vec2 size(image.width, image.height);
    const glm::vec2 position = (texCoord - glm::floor(texCoord)) * size - 0.5f;
    if (!std::isfinite(position.x) || !std::isfinite(position.y)) return glm::vec3(0.0f);
    const glm::vec2 corner = glm::floor(position), weight = position - corner;
    // From -1 to the size
    const uint32 left = static_cast<uint32>(corner.x + size.x) % image.width, top = static_cast<uint32>(corner.y + size.y) % image.height;
    const uint32 right = (left + 1) % image.width, bottom = (top + 1) % image.height;
    return glm::mix(glm::mix(GetTexel(image, left, top), GetTexel(image, right, top), weight.x),
                    glm::mix(GetTexel(image, left, bottom), GetTexel(image, right, bottom), weight.x), weight.y);
}

HitSurface GetHitSurface(const SceneBVH& bvh, const SceneRayHit& hit, const SceneBVH::MeshView& mesh, const Material& material,
                         const glm::vec3& rayDirection) {
    using Flags = MaterialTextureFlags;
    const SurfacePoint point = bvh.GetSurface(hit, mesh);
    const auto sample = [&](Flags map) { return SampleImage(*material.GetMap(map).image, point.texCoord); };
    const auto has = [&](Flags map) { return material.GetMap(map).image != nullptr; };

    HitSurface surface;
    surface.position = point.position;
    surface.geometricNormal = glm::dot(point.geometricNormal, rayDirection) > 0.0f ? -point.geometricNormal : point.geometricNormal;
    surface.front = glm::dot(surface.geometricNormal, point.normal) >= 0.0f;
    surface.smoothNormal = surface.front ? point.normal : -point.normal;
    surface.normal = surface.smoothNormal;
    if (has(Flags::HasNormalMap)) {
        surface.normal = ApplyNormalMap(sample(Flags::HasNormalMap), surface.smoothNormal, glm::mat3(bvh.GetTransforms()[hit.instance]),
                                        mesh, hit.triangle);
    }

    surface.albedo = has(Flags::HasAlbedoMap) ? sample(Flags::HasAlbedoMap) : material.GetAlbedo();
    surface.specular = material.GetSpecular();
    if (has(Flags::HasMetallicRoughnessMap)) {
        const glm::vec3 combined = sample(Flags::HasMetallicRoughnessMap);
        surface.occlusion = combined.r;
        surface.roughness = combined.g;
        surface.metallic = combined.b;
    } else {
        surface.metallic = has(Flags::HasMetallicMap) ? sample(Flags::HasMetallicMap).r : material.GetMetallic();
        surface.roughness = has(Flags::HasRoughnessMap) ? sample(Flags::HasRoughnessMap).r : material.GetRoughness();
        surface.occlusion = has(Flags::HasAOMap) ? sample(Flags::HasAOMap).r : 1.0f;
    }
    surface.roughness = glm::max(surface.roughness, 0.04f);

    surface.emission = material.GetEmissiveFactor();
    if (has(Flags::HasEmissiveMap)) surface.emission *= sample(Flags::HasEmissiveMap);
    return surface;
}

} // namespace metagfx
