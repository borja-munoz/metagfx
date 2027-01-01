// ============================================================================
// include/metagfx/renderer/HitSurface.h
// The material at a ray hit on the CPU, with the same values as getSurface() in surface.glsl
// ============================================================================
#pragma once

#include "metagfx/scene/MaterialTexture.h"
#include "metagfx/scene/SceneBVH.h"

#include <glm/glm.hpp>

namespace metagfx {

class Material;

struct HitSurface {
    glm::vec3 position;
    // All three are on the side of the ray's origin
    glm::vec3 geometricNormal;  // Of the triangle
    glm::vec3 smoothNormal;  // From the vertices
    glm::vec3 normal;  // With the normal map
    glm::vec3 albedo;
    float roughness;
    float metallic;
    float specular;
    float occlusion;
    glm::vec3 emission;
    bool front;  // Seen from the side of the vertex normals
};

// The mesh and the material must be those that were hit
HitSurface GetHitSurface(const SceneBVH& bvh, const SceneRayHit& hit, const SceneBVH::MeshView& mesh, const Material& material,
                         const glm::vec3& rayDirection);

// Linear color, bilinear and repeated as on the GPU
glm::vec3 SampleImage(const Image& image, const glm::vec2& texCoord);

} // namespace metagfx
