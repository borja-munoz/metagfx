// ============================================================================
// src/renderer/RayTracingMaterials.cpp
// ============================================================================
#include "metagfx/renderer/RayTracingMaterials.h"

#include "BufferUpload.h"
#include "metagfx/renderer/GlowingTriangles.h"
#include "metagfx/renderer/TexturePages.h"
#include "metagfx/rhi/Buffer.h"
#include "metagfx/rhi/GraphicsDevice.h"
#include "metagfx/scene/Material.h"
#include "metagfx/scene/Mesh.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>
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

// The rest is in records of four words
struct GPUHeader {
    uint32 firstMaterial, firstLight, lightCount, padding;
};

struct GPUInstance {
    glm::vec4 directions[3];
    glm::vec4 normals[3];
};
static_assert(sizeof(GPUInstance) == 96);

struct GPULight {
    glm::vec3 corner;
    float cumulative;
    glm::vec3 edgeU;
    float density;
    glm::vec3 edgeV;
    uint32 mesh;
    glm::vec3 normal;
    uint32 triangle;
    glm::vec3 radiance;
    uint32 twoSided;
};
static_assert(sizeof(GPULight) == 80);

// In GPUMaterial::flags, after those of MaterialTextureFlags
constexpr uint32 MIRROR = 1u << 16, GLASS = 1u << 17, THIN = 1u << 18, TWO_SIDED = 1u << 19;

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
    uint32 flags;
    float specular;
    float indexOfRefraction;
    float lightDensity;
    GPUTexture textures[TEXTURE_SLOTS];
};
static_assert(sizeof(GPUMaterial) == 144);

template <typename T>
void AppendRecords(std::vector<glm::uvec4>& records, const T& value) {
    static_assert(sizeof(T) % sizeof(glm::uvec4) == 0);
    const size_t first = records.size();
    records.resize(first + sizeof(T) / sizeof(glm::uvec4));
    std::memcpy(&records[first], &value, sizeof(T));
}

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
    result.indexOfRefraction = material.GetIndexOfRefraction();
    if (material.IsMirror()) result.flags |= MIRROR;
    if (material.IsTransmissive()) result.flags |= GLASS;
    if (material.IsThin()) result.flags |= THIN;
    if (material.GlowsOnBothSides()) result.flags |= TWO_SIDED;
    for (const auto& [flag, slot] : TEXTURES) {
        const Image* image = material.GetMap(flag).image.get();
        const TexturePlacement* placement = image ? pages.Find(image) : nullptr;
        if (!placement) continue;
        result.flags |= static_cast<uint32>(flag);
        result.textures[slot] = { placement->page, image->srgb ? 1u : 0u, placement->offset.x | placement->offset.y << 16,
                                  placement->size.x | placement->size.y << 16 };
    }
    return result;
}

} // namespace

RayTracingMaterials::RayTracingMaterials(Ref<GraphicsDevice> device) : m_Device(std::move(device)) {}
RayTracingMaterials::~RayTracingMaterials() = default;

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

    for (const Material* material : materials) {
        result->m_HasGlass |= material && material->IsTransmissive();
        AppendRecords(result->m_MaterialRecords, PackMaterial(material ? *material : Material(), *result->m_Pages));
    }
    const std::vector<uint32> triangles = PackTriangles(meshes);
    if (!UploadStorageBuffers(*device, {
            { triangles.data(), triangles.size() * sizeof(uint32), "Ray tracing triangles", &result->m_Triangles },
        }) || !result->SetTransforms(transforms)) {
        return nullptr;
    }
    return result;
}

bool RayTracingMaterials::SetTransforms(const std::vector<glm::mat4>& transforms) {
    if (transforms.empty()) return false;
    m_Transforms = transforms;
    if (m_Lights) m_Lights->SetTransforms(transforms);
    return UploadRecords(m_Lights.get());
}

bool RayTracingMaterials::AddLights(const std::vector<SceneBVH::MeshView>& meshes, const std::vector<const Material*>& materials) {
    auto lights = std::make_unique<GlowingTriangles>(meshes, materials);
    lights->SetTransforms(m_Transforms);
    if (!UploadRecords(lights.get())) return false;
    m_Lights = std::move(lights);
    return true;
}

bool RayTracingMaterials::UploadRecords(const GlowingTriangles* lights) {
    std::vector<glm::uvec4> records(1);  // For the header
    for (const glm::mat4& transform : m_Transforms) {
        const glm::mat3 linear(transform), normals = glm::transpose(glm::inverse(linear));
        GPUInstance instance{};
        for (int i = 0; i < 3; ++i) {
            instance.directions[i] = glm::vec4(linear[i], 0.0f);
            instance.normals[i] = glm::vec4(normals[i], 0.0f);
        }
        instance.directions[0].w = glm::determinant(linear) < 0.0f ? -1.0f : 1.0f;
        AppendRecords(records, instance);
    }

    GPUHeader header{};
    header.firstMaterial = static_cast<uint32>(records.size() - 1);
    constexpr size_t RECORDS = sizeof(GPUMaterial) / sizeof(glm::uvec4);
    for (size_t mesh = 0; mesh < m_MaterialRecords.size() / RECORDS; ++mesh) {
        GPUMaterial material;
        std::memcpy(&material, &m_MaterialRecords[mesh * RECORDS], sizeof(material));
        material.lightDensity = lights ? lights->GetMeshDensities()[mesh] : 0.0f;
        AppendRecords(records, material);
    }

    header.firstLight = static_cast<uint32>(records.size() - 1);
    if (lights) {
        header.lightCount = static_cast<uint32>(lights->GetLights().size());
        records.reserve(records.size() + lights->GetLights().size() * sizeof(GPULight) / sizeof(glm::uvec4));
        for (const GlowingTriangles::Light& light : lights->GetLights()) {
            AppendRecords(records, GPULight{ light.corner, light.cumulative, light.edgeU, light.density, light.edgeV, light.mesh,
                                             light.normal, light.triangle, light.radiance, light.twoSided ? 1u : 0u });
        }
    }
    std::memcpy(records.data(), &header, sizeof(header));
    return UploadStorageBuffers(*m_Device, { { records.data(), records.size() * sizeof(glm::uvec4),
                                               "Ray tracing materials and lights", &m_Records } });
}

std::vector<DescriptorBindingDesc> RayTracingMaterials::GetBindings(ShaderStage stages, uint32 first) const {
    return {
        // WebGPU uses the number after a texture for its sampler. Metal has only 16 samplers, so those come first.
        { first, DescriptorType::SampledTexture, stages, nullptr, m_Pages->GetColorPages(), m_Pages->GetSampler() },
        { first + 2, DescriptorType::SampledTexture, stages, nullptr, m_Pages->GetLinearPages(), m_Pages->GetSampler() },
        { first + 4, DescriptorType::StorageBuffer, stages, m_Triangles, nullptr, nullptr },
        { first + 5, DescriptorType::StorageBuffer, stages, m_Records, nullptr, nullptr },
    };
}

uint64 RayTracingMaterials::GetMemory() const {
    return m_Triangles->GetSize() + m_Records->GetSize() + m_Pages->GetMemory();
}

} // namespace metagfx
