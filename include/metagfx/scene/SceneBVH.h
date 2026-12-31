// ============================================================================
// include/metagfx/scene/SceneBVH.h
// Ray queries against a whole model, drawn once or several times
// ============================================================================
#pragma once

#include "metagfx/scene/BVH.h"

#include <glm/glm.hpp>
#include <vector>

namespace metagfx {

struct SceneRayHit {
    float t = 0.0f;                  // In multiples of the ray's direction
    uint32 mesh = 0;
    uint32 triangle = 0;             // Triangle in the mesh
    uint32 instance = 0;             // Index into the transforms
    glm::vec2 barycentrics{ 0.0f };  // Weights of the triangle's second and third vertex
    bool frontFace = true;           // By the mesh's own winding, so mirroring does not change it
};

// One mesh of one copy of the model. Matches std430.
struct BVHInstance {
    glm::mat4 worldToObject;
    uint32 mesh;
    uint32 instance;  // Index into the transforms
    uint32 padding[2] = {};
};
static_assert(sizeof(BVHInstance) == 80);

// World-space surface at a hit
struct SurfacePoint {
    glm::vec3 position;
    glm::vec3 normal;           // Interpolated from the vertices
    glm::vec3 geometricNormal;  // Of the triangle, on its front side
    glm::vec2 texCoord;
};

// A BVH per mesh, and a small one over their instances. Keeps its own copy of the positions,
// so the meshes do not have to outlive it.
class SceneBVH {
public:
    struct MeshView {
        const std::vector<Vertex>& vertices;
        const std::vector<uint32>& indices;
    };

    // Each transform places a copy of the whole model
    void Build(const std::vector<MeshView>& meshes,
               const std::vector<glm::mat4>& transforms = { glm::mat4(1.0f) });

    // Moves or changes the copies without rebuilding the meshes. Copies whose transform cannot
    // be inverted are left out.
    void SetTransforms(const std::vector<glm::mat4>& transforms);

    // Closest hit
    bool Intersect(const Ray& ray, SceneRayHit& hit) const;

    // Whether anything is hit. Faster than Intersect(), since it stops at the first hit.
    bool Occluded(const Ray& ray) const;

    // mesh must be the one that was hit
    SurfacePoint GetSurface(const SceneRayHit& hit, const MeshView& mesh) const;

    bool IsEmpty() const { return m_Nodes.empty(); }
    AABB GetBounds() const { return IsEmpty() ? AABB() : m_Nodes[0].Bounds(); }

    const std::vector<BVH>& GetMeshes() const { return m_Meshes; }
    const std::vector<BVHNode>& GetNodes() const { return m_Nodes; }  // Leaves refer to instances
    const std::vector<BVHInstance>& GetInstances() const { return m_Instances; }

    // Totals over all meshes and the instance level. depth is that of the instance level plus the deepest mesh,
    // and sahCost is not filled in.
    BVHStats GetStats() const;

private:
    template <bool AnyHit>
    bool Traverse(const Ray& ray, SceneRayHit& hit) const;

    std::vector<BVH> m_Meshes;
    std::vector<glm::mat4> m_Transforms;
    std::vector<BVHNode> m_Nodes;
    std::vector<BVHInstance> m_Instances;  // In leaf order
};

} // namespace metagfx
