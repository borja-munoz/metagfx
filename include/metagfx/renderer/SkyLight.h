// ============================================================================
// include/metagfx/renderer/SkyLight.h
// The pixels of a sky, prepared for the path tracer: bright ones are chosen more often
// ============================================================================
#pragma once

#include "metagfx/core/Types.h"

#include <glm/glm.hpp>
#include <vector>

namespace metagfx {

// Any entry is as likely, and then stands for itself or for another one (alias method)
struct SkyTexel {
    glm::vec3 radiance;
    float density;  // Probability to choose a direction in it, per solid angle
    float threshold;  // Probability to stand for itself
    uint32 other;
    uint32 padding[2];
};

class SkyLight {
public:
    // size * size colors, first row first, in PBRT v4's equal-area layout. Every pixel covers the same solid angle.
    SkyLight(uint32 size, const std::vector<glm::vec3>& pixels, const glm::mat3& worldToLight);

    // For a position in the image, from 0 to 1. In the light's space.
    static glm::vec3 GetDirection(const glm::vec2& position);

    // The same light with another number of pixels per side
    SkyLight Resized(uint32 size) const;

    uint32 GetSize() const { return m_Size; }  // 0 if it gives no light
    const std::vector<SkyTexel>& GetTexels() const { return m_Texels; }
    const glm::mat3& GetWorldToLight() const { return m_WorldToLight; }
    const glm::mat3& GetLightToWorld() const { return m_LightToWorld; }

private:
    uint32 m_Size = 0;
    std::vector<SkyTexel> m_Texels;
    glm::mat3 m_WorldToLight, m_LightToWorld;
};

} // namespace metagfx
