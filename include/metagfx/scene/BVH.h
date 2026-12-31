// ============================================================================
// include/metagfx/scene/BVH.h
// Bounding volume hierarchy over the triangles of one mesh
// ============================================================================
#pragma once

#include "metagfx/core/Types.h"
#include "metagfx/math/AABB.h"
#include "metagfx/math/Ray.h"

#include <glm/glm.hpp>
#include <vector>

namespace metagfx {

struct Vertex;

// Nodes and triangles match std430, so both arrays can go into storage buffers unchanged

struct BVHNode {
    glm::vec3 min;
    uint32 first;  // Leaf: first triangle. Otherwise: left child; the right one follows it
    glm::vec3 max;
    uint32 count;  // Triangles in a leaf, 0 for other nodes

    bool IsLeaf() const { return count > 0; }
    AABB Bounds() const { return AABB(min, max); }
};
static_assert(sizeof(BVHNode) == 32);

struct BVHTriangle {
    glm::vec3 a;
    uint32 index;  // Triangle in the mesh: its vertices start at indices[3 * index]
    glm::vec3 b;
    uint32 padding0 = 0;
    glm::vec3 c;
    uint32 padding1 = 0;
};
static_assert(sizeof(BVHTriangle) == 48);

struct RayHit {
    float t = 0.0f;                  // In multiples of the ray's direction
    uint32 triangle = 0;             // Triangle in the mesh
    glm::vec2 barycentrics{ 0.0f };  // Weights of its second and third vertex
    bool frontFace = true;
};

struct BVHStats {
    uint32 triangles = 0;
    uint32 nodes = 0;
    uint32 leaves = 0;
    uint32 depth = 0;      // Levels below the root
    float sahCost = 0.0f;  // Expected work for a ray that hits the root box
    size_t memory = 0;     // Bytes
};

class BVH {
public:
    static constexpr uint32 MAX_DEPTH = 32;  // Also the stack size that traversal needs
    static constexpr uint32 MAX_LEAF_TRIANGLES = 4;

    // Leaves out triangles that no ray can hit (no area, not finite, or indices out of range)
    // and returns how many there were
    uint32 Build(const std::vector<Vertex>& vertices, const std::vector<uint32>& indices);

    // Closest hit
    bool Intersect(const Ray& ray, RayHit& hit) const;

    // Whether anything is hit. Faster than Intersect(), since it stops at the first hit.
    bool Occluded(const Ray& ray) const;

    bool IsEmpty() const { return m_Nodes.empty(); }
    AABB GetBounds() const { return IsEmpty() ? AABB() : m_Nodes[0].Bounds(); }

    const std::vector<BVHNode>& GetNodes() const { return m_Nodes; }  // The root is first
    const std::vector<BVHTriangle>& GetTriangles() const { return m_Triangles; }
    BVHStats GetStats() const;

private:
    template <bool AnyHit>
    bool Traverse(const Ray& ray, RayHit& hit) const;

    std::vector<BVHNode> m_Nodes;
    std::vector<BVHTriangle> m_Triangles;
};

} // namespace metagfx
