// ============================================================================
// include/metagfx/scene/Material.h
// ============================================================================
#pragma once

#include "metagfx/core/Types.h"
#include "metagfx/scene/MaterialTexture.h"
#include <array>
#include <glm/glm.hpp>

namespace metagfx {

// Material texture flags (bit flags for shader)
enum class MaterialTextureFlags : uint32 {
    None = 0,
    HasAlbedoMap = 1 << 0,              // Bit 0: Albedo/base color texture
    HasNormalMap = 1 << 1,              // Bit 1: Normal map (tangent space)
    HasMetallicMap = 1 << 2,            // Bit 2: Metallic texture (grayscale)
    HasRoughnessMap = 1 << 3,           // Bit 3: Roughness texture (grayscale)
    HasMetallicRoughnessMap = 1 << 4,   // Bit 4: Combined metallic-roughness (glTF: G=roughness, B=metallic)
    HasAOMap = 1 << 5,                  // Bit 5: Ambient occlusion map (grayscale)
    HasEmissiveMap = 1 << 6             // Bit 6: Emissive texture (RGB)
};

// GPU-side structure (std140 layout compatible)
// Total size: 48 bytes.  Layout must exactly match the GLSL MaterialUBO block.
struct MaterialProperties {
    glm::vec3 albedo;         // 12 bytes (offset  0)  - Base color
    float roughness;          //  4 bytes (offset 12)  - Surface roughness [0,1]
    float metallic;           //  4 bytes (offset 16)  - Metallic property [0,1]
    uint32 textureFlags;      //  4 bytes (offset 20)  - MaterialTextureFlags bitmask
    float specular = 1.0f;    //  4 bytes (offset 24)  - Strength of the reflection of non-metals, 0 = matte
    float padding1;           //  4 bytes (offset 28)  - Padding for vec3 alignment
    glm::vec3 emissiveFactor; // 12 bytes (offset 32)  - Emissive color multiplier
    float padding2;           //  4 bytes (offset 44)  - Padding to 48 bytes
};

class Material {
public:
    // Constructor with default material properties
    Material(const glm::vec3& albedo = glm::vec3(0.8f),
             float roughness = 0.5f,
             float metallic = 0.0f);

    // Setters with validation
    void SetAlbedo(const glm::vec3& albedo);
    void SetRoughness(float roughness);
    void SetMetallic(float metallic);
    void SetSpecular(float specular);  // Of non-metals: 1 = like plastic, 0 = perfectly matte
    void SetEmissiveFactor(const glm::vec3& emissive);

    // Getters
    const MaterialProperties& GetProperties() const { return m_Properties; }
    const glm::vec3& GetAlbedo() const { return m_Properties.albedo; }
    float GetRoughness() const { return m_Properties.roughness; }
    float GetMetallic() const { return m_Properties.metallic; }
    float GetSpecular() const { return m_Properties.specular; }
    const glm::vec3& GetEmissiveFactor() const { return m_Properties.emissiveFactor; }

    // Texture management. which is a single flag. Without that map, the result is empty.
    void SetMap(MaterialTextureFlags which, const MaterialTexture& texture);
    const MaterialTexture& GetMap(MaterialTextureFlags which) const;

    void SetAlbedoMap(const MaterialTexture& texture) { SetMap(MaterialTextureFlags::HasAlbedoMap, texture); }
    Ref<rhi::Texture> GetAlbedoMap() const { return GetMap(MaterialTextureFlags::HasAlbedoMap).gpu; }
    bool HasAlbedoMap() const { return (m_TextureFlags & static_cast<uint32>(MaterialTextureFlags::HasAlbedoMap)) != 0; }

    void SetNormalMap(const MaterialTexture& texture) { SetMap(MaterialTextureFlags::HasNormalMap, texture); }
    Ref<rhi::Texture> GetNormalMap() const { return GetMap(MaterialTextureFlags::HasNormalMap).gpu; }
    bool HasNormalMap() const { return (m_TextureFlags & static_cast<uint32>(MaterialTextureFlags::HasNormalMap)) != 0; }

    void SetMetallicMap(const MaterialTexture& texture) { SetMap(MaterialTextureFlags::HasMetallicMap, texture); }
    Ref<rhi::Texture> GetMetallicMap() const { return GetMap(MaterialTextureFlags::HasMetallicMap).gpu; }
    bool HasMetallicMap() const { return (m_TextureFlags & static_cast<uint32>(MaterialTextureFlags::HasMetallicMap)) != 0; }

    void SetRoughnessMap(const MaterialTexture& texture) { SetMap(MaterialTextureFlags::HasRoughnessMap, texture); }
    Ref<rhi::Texture> GetRoughnessMap() const { return GetMap(MaterialTextureFlags::HasRoughnessMap).gpu; }
    bool HasRoughnessMap() const { return (m_TextureFlags & static_cast<uint32>(MaterialTextureFlags::HasRoughnessMap)) != 0; }

    void SetMetallicRoughnessMap(const MaterialTexture& texture) { SetMap(MaterialTextureFlags::HasMetallicRoughnessMap, texture); }
    Ref<rhi::Texture> GetMetallicRoughnessMap() const { return GetMap(MaterialTextureFlags::HasMetallicRoughnessMap).gpu; }
    bool HasMetallicRoughnessMap() const { return (m_TextureFlags & static_cast<uint32>(MaterialTextureFlags::HasMetallicRoughnessMap)) != 0; }

    void SetAOMap(const MaterialTexture& texture) { SetMap(MaterialTextureFlags::HasAOMap, texture); }
    Ref<rhi::Texture> GetAOMap() const { return GetMap(MaterialTextureFlags::HasAOMap).gpu; }
    bool HasAOMap() const { return (m_TextureFlags & static_cast<uint32>(MaterialTextureFlags::HasAOMap)) != 0; }

    void SetEmissiveMap(const MaterialTexture& texture) { SetMap(MaterialTextureFlags::HasEmissiveMap, texture); }
    Ref<rhi::Texture> GetEmissiveMap() const { return GetMap(MaterialTextureFlags::HasEmissiveMap).gpu; }
    bool HasEmissiveMap() const { return (m_TextureFlags & static_cast<uint32>(MaterialTextureFlags::HasEmissiveMap)) != 0; }

    uint32 GetTextureFlags() const { return m_TextureFlags; }

    // Perfectly smooth, uncoated metal: can be rendered with a planar reflection if flat
    void SetMirror(bool mirror) { m_IsMirror = mirror; }
    bool IsMirror() const { return m_IsMirror; }

    // Light passes through, as with glass
    void SetTransmissive(bool transmissive) { m_IsTransmissive = transmissive; }
    bool IsTransmissive() const { return m_IsTransmissive; }

    // Glass: the index of refraction, and whether the surface is a whole sheet, which does not bend light,
    // instead of the border of a solid. Only for the path tracer.
    void SetGlass(float indexOfRefraction, bool thin) { m_IndexOfRefraction = indexOfRefraction; m_IsThin = thin; }
    float GetIndexOfRefraction() const { return m_IndexOfRefraction; }
    bool IsThin() const { return m_IsThin; }

    // The mesh of a light in the scene. Not for surfaces that only glow.
    void SetAreaLight(bool areaLight, bool twoSided = true) { m_IsAreaLight = areaLight; m_GlowsOnBothSides = twoSided; }
    bool IsAreaLight() const { return m_IsAreaLight; }

    // Otherwise only on the side of the vertex normals. The path tracer respects this, the others always show the glow.
    bool GlowsOnBothSides() const { return m_GlowsOnBothSides; }

    // For ray-traced shadows. A light is a point inside its own mesh, and often behind glass.
    bool BlocksLight() const { return !m_IsTransmissive && !m_IsAreaLight; }

private:
    MaterialProperties m_Properties;

    std::array<MaterialTexture, 7> m_Maps;  // In the order of the flags
    uint32 m_TextureFlags = 0;
    bool m_IsMirror = false;
    bool m_IsTransmissive = false;
    float m_IndexOfRefraction = 1.5f;
    bool m_IsThin = false;
    bool m_IsAreaLight = false;
    bool m_GlowsOnBothSides = true;
};

} // namespace metagfx
