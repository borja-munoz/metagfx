// ============================================================================
// src/renderer/RayTracingMaterials.cpp
// ============================================================================
#include "metagfx/renderer/RayTracingMaterials.h"

#include "BufferUpload.h"
#include "metagfx/renderer/TexturePages.h"
#include "metagfx/rhi/Buffer.h"
#include "metagfx/rhi/GraphicsDevice.h"
#include "metagfx/scene/Material.h"
#include "metagfx/scene/Mesh.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <glm/gtc/packing.hpp>
#include <utility>

namespace metagfx {

using namespace rhi;

namespace {

// These match surface.glsl
struct GPUTriangle {
    uint32 normals[3];
    uint32 geometricNormal;
    glm::vec2 texCoords[3];
    uint32 tangent;
    float uvSign;
};
static_assert(sizeof(GPUTriangle) == 48);
constexpr uint32 TRIANGLE_WORDS = sizeof(GPUTriangle) / sizeof(uint32);

struct GPUInstance {
    glm::mat4 objectToWorld;
    glm::mat4 normalMatrix;
};
static_assert(sizeof(GPUInstance) == 128);

struct GPUTexture {
    uint32 page = 0;
    uint32 srgb = 0;
    uint32 offset = 0, size = 0;  // x in the lower 16 bits, y in the upper ones
};

enum TextureSlot { ALBEDO, NORMAL, METALLIC, ROUGHNESS, OCCLUSION, EMISSIVE, TEXTURE_SLOTS };

struct GPUMaterial {
    glm::vec3 albedo;
    float roughness;
    glm::vec3 emissive;
    float metallic;
    uint32 textureFlags;
    float specular;
    uint32 padding[2];
    GPUTexture textures[TEXTURE_SLOTS];
};
static_assert(sizeof(GPUMaterial) == 144);

// The combined map takes the place of the metallic one
constexpr std::pair<MaterialTextureFlags, TextureSlot> TEXTURES[] = {
    { MaterialTextureFlags::HasAlbedoMap, ALBEDO },       { MaterialTextureFlags::HasNormalMap, NORMAL },
    { MaterialTextureFlags::HasMetallicMap, METALLIC },   { MaterialTextureFlags::HasRoughnessMap, ROUGHNESS },
    { MaterialTextureFlags::HasAOMap, OCCLUSION },        { MaterialTextureFlags::HasEmissiveMap, EMISSIVE },
    { MaterialTextureFlags::HasMetallicRoughnessMap, METALLIC },
};

// Octahedral mapping
uint32 PackNormal(const glm::vec3& normal) {
    const glm::vec3 n = normal / (std::abs(normal.x) + std::abs(normal.y) + std::abs(normal.z));
    glm::vec2 p(n);
    if (n.z < 0.0f) {
        p.x = (1.0f - std::abs(n.y)) * (n.x >= 0.0f ? 1.0f : -1.0f);
        p.y = (1.0f - std::abs(n.x)) * (n.y >= 0.0f ? 1.0f : -1.0f);
    }
    return glm::packSnorm2x16(p);
}

bool IsUsable(const glm::vec3& direction) {
    const float length = glm::length(direction);
    return std::isfinite(length) && length > 1e-12f;
}

GPUTriangle MakeTriangle(const Vertex& a, const Vertex& b, const Vertex& c) {
    const glm::vec3 ab = b.position - a.position, ac = c.position - a.position;
    glm::vec3 geometricNormal = glm::cross(ab, ac);
    geometricNormal = IsUsable(geometricNormal) ? glm::normalize(geometricNormal) : glm::vec3(0.0f, 1.0f, 0.0f);

    GPUTriangle triangle{};
    triangle.geometricNormal = PackNormal(geometricNormal);
    const Vertex* corners[] = { &a, &b, &c };
    for (int i = 0; i < 3; ++i) {
        triangle.normals[i] = PackNormal(IsUsable(corners[i]->normal) ? corners[i]->normal : geometricNormal);
        triangle.texCoords[i] = corners[i]->texCoord;
    }

    // The direction in which u grows while v stays the same
    const glm::vec2 uvAB = b.texCoord - a.texCoord, uvAC = c.texCoord - a.texCoord;
    const float area = uvAB.x * uvAC.y - uvAB.y * uvAC.x;
    const float sign = area < 0.0f ? -1.0f : 1.0f;
    glm::vec3 tangent = sign * (ab * uvAC.y - ac * uvAB.y);
    const float length = std::max({ std::abs(tangent.x), std::abs(tangent.y), std::abs(tangent.z) });
    if (area != 0.0f && std::isfinite(area) && std::isfinite(length) && length > 0.0f) {
        triangle.tangent = PackNormal(tangent / length);
        triangle.uvSign = sign;
    }
    return triangle;
}

// Where each mesh starts, then the triangles
std::vector<uint32> PackTriangles(const std::vector<SceneBVH::MeshView>& meshes) {
    std::vector<uint32> words(meshes.size());
    for (size_t i = 0; i < meshes.size(); ++i) {
        const std::vector<Vertex>& vertices = meshes[i].vertices;
        const std::vector<uint32>& indices = meshes[i].indices;
        words[i] = static_cast<uint32>(words.size());
        words.reserve(words.size() + indices.size() / 3 * TRIANGLE_WORDS);
        for (size_t first = 0; first + 2 < indices.size(); first += 3) {
            const uint32 a = indices[first], b = indices[first + 1], c = indices[first + 2];
            GPUTriangle triangle{};  // No ray can hit one with invalid indices
            if (std::max({ a, b, c }) < vertices.size()) triangle = MakeTriangle(vertices[a], vertices[b], vertices[c]);
            const auto packed = std::bit_cast<std::array<uint32, TRIANGLE_WORDS>>(triangle);
            words.insert(words.end(), packed.begin(), packed.end());
        }
    }
    return words;
}

GPUMaterial PackMaterial(const Material& material, const TexturePages& pages) {
    GPUMaterial result{};
    result.albedo = material.GetAlbedo();
    result.roughness = material.GetRoughness();
    result.emissive = material.GetEmissiveFactor();
    result.metallic = material.GetMetallic();
    result.specular = material.GetSpecular();
    for (const auto& [flag, slot] : TEXTURES) {
        const Image* image = material.GetMap(flag).image.get();
        const TexturePlacement* placement = image ? pages.Find(image) : nullptr;
        if (!placement) continue;
        result.textureFlags |= static_cast<uint32>(flag);
        result.textures[slot] = { placement->page, image->srgb ? 1u : 0u, placement->offset.x | placement->offset.y << 16,
                                  placement->size.x | placement->size.y << 16 };
    }
    return result;
}

} // namespace

std::unique_ptr<RayTracingMaterials> RayTracingMaterials::Create(Ref<GraphicsDevice> device,
                                                                 const std::vector<SceneBVH::MeshView>& meshes,
                                                                 const std::vector<const Material*>& materials,
                                                                 const std::vector<glm::mat4>& transforms) {
    if (meshes.empty() || meshes.size() != materials.size()) return nullptr;
    std::unique_ptr<RayTracingMaterials> result(new RayTracingMaterials(device));

    std::vector<const Image*> images;
    for (const Material* material : materials) {
        for (const auto& [flag, slot] : TEXTURES) {
            if (material) images.push_back(material->GetMap(flag).image.get());
        }
    }
    result->m_Pages = TexturePages::Create(*device, images);
    if (!result->m_Pages) return nullptr;

    std::vector<GPUMaterial> packed;
    for (const Material* material : materials) {
        packed.push_back(PackMaterial(material ? *material : Material(), *result->m_Pages));
    }
    const std::vector<uint32> triangles = PackTriangles(meshes);
    if (!UploadStorageBuffers(*device, {
            { triangles.data(), triangles.size() * sizeof(uint32), "Ray tracing triangles", &result->m_Triangles },
            { packed.data(), packed.size() * sizeof(GPUMaterial), "Ray tracing materials", &result->m_Materials },
        }) || !result->SetTransforms(transforms)) {
        return nullptr;
    }
    return result;
}

bool RayTracingMaterials::SetTransforms(const std::vector<glm::mat4>& transforms) {
    std::vector<GPUInstance> instances;
    for (const glm::mat4& transform : transforms) {
        const glm::mat3 linear(transform);
        GPUInstance instance{ transform, glm::mat4(glm::transpose(glm::inverse(linear))) };
        instance.normalMatrix[3][3] = glm::determinant(linear) < 0.0f ? -1.0f : 1.0f;
        instances.push_back(instance);
    }
    return !instances.empty() &&
           UploadStorageBuffers(*m_Device, { { instances.data(), instances.size() * sizeof(GPUInstance),
                                               "Ray tracing instances", &m_Instances } });
}

std::vector<DescriptorBindingDesc> RayTracingMaterials::GetBindings(ShaderStage stages, uint32 first) const {
    return {
        // WebGPU uses the number after a texture for its sampler. Metal has only 16 samplers, so those come first.
        { first, DescriptorType::SampledTexture, stages, nullptr, m_Pages->GetColorPages(), m_Pages->GetSampler() },
        { first + 2, DescriptorType::SampledTexture, stages, nullptr, m_Pages->GetLinearPages(), m_Pages->GetSampler() },
        { first + 4, DescriptorType::StorageBuffer, stages, m_Triangles, nullptr, nullptr },
        { first + 5, DescriptorType::StorageBuffer, stages, m_Instances, nullptr, nullptr },
        { first + 6, DescriptorType::StorageBuffer, stages, m_Materials, nullptr, nullptr },
    };
}

uint64 RayTracingMaterials::GetMemory() const {
    return m_Triangles->GetSize() + m_Instances->GetSize() + m_Materials->GetSize() + m_Pages->GetMemory();
}

} // namespace metagfx
