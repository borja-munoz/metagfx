// ============================================================================
// src/renderer/GlowingTriangles.cpp
// ============================================================================
#include "metagfx/renderer/GlowingTriangles.h"
#include "metagfx/renderer/HitSurface.h"
#include "metagfx/scene/Material.h"
#include "metagfx/scene/Mesh.h"

#include <algorithm>
#include <cmath>

namespace metagfx {

namespace {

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

GlowingTriangles::GlowingTriangles(const std::vector<SceneBVH::MeshView>& meshes, const std::vector<const Material*>& materials) {
    for (size_t mesh = 0; mesh < meshes.size(); ++mesh) {
        const Material* material = mesh < materials.size() ? materials[mesh] : nullptr;
        const glm::vec3 radiance = material ? AverageRadiance(*material) : glm::vec3(0.0f);
        const float brightness = glm::dot(radiance, glm::vec3(0.2126f, 0.7152f, 0.0722f));
        m_Glows.push_back({ radiance, brightness, material && material->GlowsOnBothSides() });
        if (brightness <= 0.0f) continue;

        const auto& [vertices, indices, blocksLight] = meshes[mesh];
        for (size_t i = 0; i + 2 < indices.size(); i += 3) {
            if (std::max({ indices[i], indices[i + 1], indices[i + 2] }) >= vertices.size()) continue;
            const Vertex &a = vertices[indices[i]], &b = vertices[indices[i + 1]], &c = vertices[indices[i + 2]];
            m_Sources.push_back({ { a.position, b.position, c.position }, a.normal + b.normal + c.normal,
                                  static_cast<uint32>(mesh), static_cast<uint32>(i / 3) });
        }
    }
    m_MeshDensities.resize(meshes.size(), 0.0f);
}

void GlowingTriangles::SetTransforms(const std::vector<glm::mat4>& transforms) {
    m_Lights.clear();
    double total = 0.0;
    std::vector<double> sums;
    for (const glm::mat4& transform : transforms) {
        const glm::mat3 linear(transform);
        if (glm::determinant(linear) == 0.0f) continue;  // Not in the BVH either
        const glm::mat3 normalMatrix = glm::transpose(glm::inverse(linear));

        for (const Source& source : m_Sources) {
            const glm::vec3 ab = source.corners[1] - source.corners[0], ac = source.corners[2] - source.corners[0];
            Light light{};
            light.corner = glm::vec3(transform * glm::vec4(source.corners[0], 1.0f));
            light.edgeU = linear * ab;
            light.edgeV = linear * ac;
            const float area = 0.5f * glm::length(glm::cross(light.edgeU, light.edgeV));
            if (!std::isfinite(area) || area <= 0.0f) continue;

            // The vertex normals tell which side shines
            light.normal = glm::normalize(normalMatrix * glm::cross(ab, ac));
            if (glm::dot(normalMatrix * source.normal, light.normal) < 0.0f) light.normal = -light.normal;
            const MeshGlow& glow = m_Glows[source.mesh];
            light.radiance = glow.radiance;
            light.twoSided = glow.twoSided;
            light.mesh = source.mesh;
            light.triangle = source.triangle;
            m_Lights.push_back(light);
            total += static_cast<double>(glow.brightness) * area;
            sums.push_back(total);
        }
    }
    for (size_t mesh = 0; mesh < m_Glows.size(); ++mesh) {
        m_MeshDensities[mesh] = total > 0.0 ? static_cast<float>(std::max(m_Glows[mesh].brightness, 0.0f) / total) : 0.0f;
    }
    for (size_t i = 0; i < m_Lights.size(); ++i) {
        m_Lights[i].density = m_MeshDensities[m_Lights[i].mesh];
        m_Lights[i].cumulative = static_cast<float>(sums[i] / total);
    }
}

} // namespace metagfx
