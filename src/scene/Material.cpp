// ============================================================================
// src/scene/Material.cpp
// ============================================================================
#include "metagfx/scene/Material.h"
#include "metagfx/core/Logger.h"
#include <algorithm>
#include <bit>

namespace metagfx {

Material::Material(const glm::vec3& albedo, float roughness, float metallic) {
    SetAlbedo(albedo);
    SetRoughness(roughness);
    SetMetallic(metallic);
    SetEmissiveFactor(glm::vec3(0.0f));  // Default: no emission

    // Initialize padding and flags to zero
    m_Properties.textureFlags = 0;
    m_Properties.padding1 = 0.0f;
    m_Properties.padding2 = 0.0f;
}

void Material::SetAlbedo(const glm::vec3& albedo) {
    // Clamp albedo components to [0, 1] range
    m_Properties.albedo = glm::clamp(albedo, glm::vec3(0.0f), glm::vec3(1.0f));
}

void Material::SetRoughness(float roughness) {
    // Clamp roughness to [0, 1] range
    m_Properties.roughness = std::clamp(roughness, 0.0f, 1.0f);
}

void Material::SetMetallic(float metallic) {
    // Clamp metallic to [0, 1] range
    m_Properties.metallic = std::clamp(metallic, 0.0f, 1.0f);
}

void Material::SetSpecular(float specular) {
    m_Properties.specular = std::clamp(specular, 0.0f, 1.0f);
}

void Material::SetEmissiveFactor(const glm::vec3& emissive) {
    // Emissive can be > 1.0 for HDR emissive materials
    // Only clamp to non-negative values
    m_Properties.emissiveFactor = glm::max(emissive, glm::vec3(0.0f));
}

void Material::SetMap(MaterialTextureFlags which, const MaterialTexture& texture) {
    const uint32 flag = static_cast<uint32>(which);
    m_Maps[std::countr_zero(flag)] = texture;
    m_TextureFlags = texture ? m_TextureFlags | flag : m_TextureFlags & ~flag;
    m_Properties.textureFlags = m_TextureFlags;
}

const MaterialTexture& Material::GetMap(MaterialTextureFlags which) const {
    return m_Maps[std::countr_zero(static_cast<uint32>(which))];
}

} // namespace metagfx
