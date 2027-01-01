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
    uint32 rootNode = 0;    // For the GPU, where all meshes share one list of nodes
    uint32 shadowRoot = 0;  // For the GPU, the same in all of them: SceneBVH::GetShadowRoot()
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
        bool blocksLight = true;  // Shadow rays pass through the others, such as glass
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

    // The same for shadow rays, which only see the meshes that block light
    bool Shadowed(const Ray& ray) const;

    // mesh must be the one that was hit
    SurfacePoint GetSurface(const SceneRayHit& hit, const MeshView& mesh) const;

    const std::vector<glm::mat4>& GetTransforms() const { return m_Transforms; }

    bool IsEmpty() const { return m_Nodes.empty(); }
    AABB GetBounds() const { return IsEmpty() ? AABB() : m_Nodes[0].Bounds(); }

    const std::vector<BVH>& GetMeshes() const { return m_Meshes; }
    const std::vector<BVHNode>& GetNodes() const { return m_Nodes; }  // Leaves refer to instances
    const std::vector<BVHInstance>& GetInstances() const { return m_Instances; }

    // Shadow rays start at this node, which has only meshes that block light below it
    static constexpr uint32 NO_NODE = UINT32_MAX;
    uint32 GetShadowRoot() const { return m_ShadowRoot; }

    // Totals over all meshes and the instance level. depth is that of the instance level plus the deepest mesh,
    // and sahCost is not filled in.
    BVHStats GetStats() const;

private:
    enum class Query { Closest, Any, Shadow };
    template <Query Type>
    bool Traverse(const Ray& ray, SceneRayHit& hit) const;

    std::vector<BVH> m_Meshes;
    std::vector<bool> m_BlocksLight;  // Of each mesh
    std::vector<glm::mat4> m_Transforms;
    std::vector<BVHNode> m_Nodes;
    std::vector<BVHInstance> m_Instances;  // In leaf order
    uint32 m_ShadowRoot = NO_NODE;
};

} // namespace metagfx
