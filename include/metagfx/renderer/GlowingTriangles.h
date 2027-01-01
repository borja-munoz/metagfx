// ============================================================================
// include/metagfx/renderer/GlowingTriangles.h
// The triangles that light a scene, and how often the path tracers choose each
// ============================================================================
#pragma once

#include "metagfx/core/Types.h"
#include "metagfx/scene/SceneBVH.h"

#include <glm/glm.hpp>
#include <vector>

namespace metagfx {

class Material;

class GlowingTriangles {
public:
    // As LightTriangle in path/sampling.glsl, in world space
    struct Light {
        glm::vec3 corner, edgeU, edgeV;
        glm::vec3 normal;  // On the side that shines
        glm::vec3 radiance;  // On average, if there is a texture
        float cumulative;
        float density;
        bool twoSided;
        uint32 mesh, triangle;  // Where it comes from
    };

    // materials has one per mesh, and null does not glow. Both are only used here.
    GlowingTriangles(const std::vector<SceneBVH::MeshView>& meshes, const std::vector<const Material*>& materials);

    // One per copy of the model. There are no lights before this.
    void SetTransforms(const std::vector<glm::mat4>& transforms);

    const std::vector<Light>& GetLights() const { return m_Lights; }
    const std::vector<float>& GetMeshDensities() const { return m_MeshDensities; }  // Light::density, 0 if it does not glow

private:
    struct Source {
        glm::vec3 corners[3];
        glm::vec3 normal;  // Sum of those of the vertices
        uint32 mesh, triangle;
    };
    struct MeshGlow {
        glm::vec3 radiance;
        float brightness;
        bool twoSided;
    };
    std::vector<Source> m_Sources;
    std::vector<MeshGlow> m_Glows;  // One per mesh
    std::vector<Light> m_Lights;
    std::vector<float> m_MeshDensities;
};

} // namespace metagfx
