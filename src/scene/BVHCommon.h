// ============================================================================
// src/scene/BVHCommon.h
// Building and traversal shared by BVH and SceneBVH
// ============================================================================
#pragma once

#include "metagfx/math/Intersect.h"
#include "metagfx/scene/BVH.h"

#include <utility>
#include <vector>

namespace metagfx {

// Something to put in a leaf: a triangle or an instance
struct BVHPrimitive {
    AABB bounds;
    glm::vec3 center;
    uint32 index;  // For the caller
};

// Sorts the primitives into leaf order and returns the nodes, root first. If there are primitives on both
// sides of separate, the first ones get node 1 and all below it for themselves.
std::vector<BVHNode> BuildHierarchy(std::vector<BVHPrimitive>& primitives, uint32 maxLeafSize, uint32 separate = 0);

struct HierarchyShape {
    uint32 leaves = 0;
    uint32 depth = 0;
    float sahCost = 0.0f;
};
HierarchyShape MeasureHierarchy(const std::vector<BVHNode>& nodes);

// Visits the leaves a ray passes through, roughly from near to far. testLeaf(first, count)
// lowers closest when it finds a hit, and returns true to stop the search. Only looks at root and below.
template <typename TestLeaf>
void TraverseHierarchy(const std::vector<BVHNode>& nodes, const RayIntersector& intersector,
                       const float& closest, TestLeaf&& testLeaf, uint32 root = 0) {
    float tEnter;
    if (root >= nodes.size() || !intersector.IntersectBox(nodes[root].Bounds(), closest, tEnter)) return;

    // One waiting sibling per level at most
    struct Entry { uint32 node; float tEnter; };
    Entry stack[BVH::MAX_DEPTH];
    uint32 stackSize = 0;
    uint32 current = root;

    while (true) {
        const BVHNode& node = nodes[current];
        if (node.IsLeaf()) {
            if (testLeaf(node.first, node.count)) return;
        } else {
            uint32 near = node.first, far = node.first + 1;
            float tNear, tFar;
            const bool hitNear = intersector.IntersectBox(nodes[near].Bounds(), closest, tNear);
            const bool hitFar  = intersector.IntersectBox(nodes[far].Bounds(), closest, tFar);
            if (hitNear && hitFar) {
                if (tFar < tNear) {
                    std::swap(near, far);
                    std::swap(tNear, tFar);
                }
                stack[stackSize++] = { far, tFar };
                current = near;
                continue;
            }
            if (hitNear || hitFar) {
                current = hitNear ? near : far;
                continue;
            }
        }

        // Next waiting node that starts before the closest hit so far
        while (stackSize > 0 && stack[stackSize - 1].tEnter > closest) --stackSize;
        if (stackSize == 0) return;
        current = stack[--stackSize].node;
    }
}

} // namespace metagfx
