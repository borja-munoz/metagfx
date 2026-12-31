// ============================================================================
// src/scene/BVH.cpp
// ============================================================================
#include "metagfx/scene/BVH.h"
#include "metagfx/core/Logger.h"
#include "metagfx/math/Intersect.h"
#include "metagfx/scene/Mesh.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <utility>

namespace metagfx {

namespace {

constexpr int BIN_COUNT = 16;

// Relative to one triangle test
constexpr float NODE_COST = 1.0f;

struct BuildTriangle {
    AABB bounds;
    glm::vec3 center;
    uint32 index;
};

struct Split {
    int axis = -1;  // -1 = none found
    int bin = 0;    // First bin on the right side
    float cost = std::numeric_limits<float>::infinity();
};

// Maps triangle centers to bins along one axis
struct Binning {
    int axis;
    float origin, scale;

    Binning(const AABB& centers, int binAxis)
        : axis(binAxis), origin(centers.min[binAxis])
        , scale(static_cast<float>(BIN_COUNT) / (centers.max[binAxis] - centers.min[binAxis])) {}

    bool IsValid() const { return std::isfinite(scale) && scale > 0.0f; }

    int operator()(const BuildTriangle& triangle) const {
        return std::min(static_cast<int>((triangle.center[axis] - origin) * scale), BIN_COUNT - 1);
    }
};

bool IsFinite(const glm::vec3& v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

// Levels below a node that halving it needs to reach leaves
uint32 LevelsWhenHalved(uint32 count) {
    const uint32 leaves = (count + BVH::MAX_LEAF_TRIANGLES - 1) / BVH::MAX_LEAF_TRIANGLES;
    return static_cast<uint32>(std::bit_width(leaves - 1));
}

// Surface area heuristic: a child is visited in proportion to its area
Split FindSplit(const BuildTriangle* begin, const BuildTriangle* end, const AABB& bounds, const AABB& centers) {
    Split best;
    for (int axis = 0; axis < 3; ++axis) {
        const Binning binOf(centers, axis);
        if (!binOf.IsValid()) continue;

        struct Bin { AABB bounds; uint32 count = 0; } bins[BIN_COUNT];
        for (const BuildTriangle* triangle = begin; triangle != end; ++triangle) {
            Bin& bin = bins[binOf(*triangle)];
            bin.bounds.Grow(triangle->bounds);
            ++bin.count;
        }

        // Area times count of everything from a bin to the right end
        float rightCost[BIN_COUNT];
        uint32 rightCount[BIN_COUNT];
        AABB side;
        uint32 count = 0;
        for (int i = BIN_COUNT - 1; i > 0; --i) {
            side.Grow(bins[i].bounds);
            count += bins[i].count;
            rightCost[i] = side.SurfaceArea() * static_cast<float>(count);
            rightCount[i] = count;
        }

        side = AABB();
        count = 0;
        for (int i = 1; i < BIN_COUNT; ++i) {
            side.Grow(bins[i - 1].bounds);
            count += bins[i - 1].count;
            if (count == 0 || rightCount[i] == 0) continue;
            const float cost = side.SurfaceArea() * static_cast<float>(count) + rightCost[i];
            if (cost < best.cost) best = { axis, i, cost };
        }
    }
    best.cost = NODE_COST + best.cost / bounds.SurfaceArea();
    return best;
}

// Splits the triangles in half along the widest axis of their centers
BuildTriangle* SplitInHalf(BuildTriangle* begin, BuildTriangle* end, const AABB& centers) {
    const glm::vec3 size = centers.max - centers.min;
    const int axis = size.x > size.y ? (size.x > size.z ? 0 : 2) : (size.y > size.z ? 1 : 2);
    BuildTriangle* middle = begin + (end - begin) / 2;
    std::nth_element(begin, middle, end, [axis](const BuildTriangle& a, const BuildTriangle& b) {
        return a.center[axis] < b.center[axis];
    });
    return middle;
}

} // namespace

void BVH::Build(const std::vector<Vertex>& vertices, const std::vector<uint32>& indices) {
    m_Nodes.clear();
    m_Triangles.clear();

    const uint32 triangleCount = static_cast<uint32>(indices.size() / 3);
    std::vector<BuildTriangle> triangles;
    triangles.reserve(triangleCount);
    for (uint32 i = 0; i < triangleCount; ++i) {
        const uint32 *corner = &indices[3 * static_cast<size_t>(i)];
        if (std::max({ corner[0], corner[1], corner[2] }) >= vertices.size()) continue;

        const glm::vec3 &a = vertices[corner[0]].position, &b = vertices[corner[1]].position,
                        &c = vertices[corner[2]].position;
        if (!IsFinite(a) || !IsFinite(b) || !IsFinite(c)) continue;
        // In double, so tiny triangles do not underflow
        if (glm::cross(glm::dvec3(b) - glm::dvec3(a), glm::dvec3(c) - glm::dvec3(a)) == glm::dvec3(0.0)) continue;

        BuildTriangle& triangle = triangles.emplace_back();
        triangle.bounds.Grow(a);
        triangle.bounds.Grow(b);
        triangle.bounds.Grow(c);
        triangle.center = triangle.bounds.Center();
        triangle.index = i;
    }
    if (triangles.size() < triangleCount) {
        METAGFX_WARN << "BVH: left out " << triangleCount - triangles.size() << " of " << triangleCount
                     << " triangles (no area, not finite, or indices out of range)";
    }
    if (triangles.empty()) return;

    struct Task { uint32 node, first, count, depth; };
    std::vector<Task> tasks{ { 0, 0, static_cast<uint32>(triangles.size()), 0 } };
    m_Nodes.reserve(triangles.size());
    m_Nodes.emplace_back();

    while (!tasks.empty()) {
        const Task task = tasks.back();
        tasks.pop_back();
        BuildTriangle* begin = triangles.data() + task.first;
        BuildTriangle* end = begin + task.count;

        AABB bounds, centers;
        for (const BuildTriangle* triangle = begin; triangle != end; ++triangle) {
            bounds.Grow(triangle->bounds);
            centers.Grow(triangle->center);
        }
        m_Nodes[task.node].min = bounds.min;
        m_Nodes[task.node].max = bounds.max;

        BuildTriangle* middle = nullptr;
        if (task.count > 1 && task.depth + LevelsWhenHalved(task.count) < MAX_DEPTH) {
            const Split split = FindSplit(begin, end, bounds, centers);
            if (split.axis >= 0 &&
                (task.count > MAX_LEAF_TRIANGLES || split.cost < static_cast<float>(task.count))) {
                const Binning binOf(centers, split.axis);
                middle = std::partition(begin, end, [&](const BuildTriangle& triangle) {
                    return binOf(triangle) < split.bin;
                });
            }
        }
        if (!middle) {
            if (task.count <= MAX_LEAF_TRIANGLES) {
                m_Nodes[task.node].first = task.first;
                m_Nodes[task.node].count = task.count;
                continue;
            }
            // All centers coincide, or the depth limit is near
            middle = SplitInHalf(begin, end, centers);
        }

        const uint32 left = static_cast<uint32>(m_Nodes.size());
        const uint32 leftCount = static_cast<uint32>(middle - begin);
        m_Nodes[task.node].first = left;
        m_Nodes[task.node].count = 0;
        m_Nodes.emplace_back();
        m_Nodes.emplace_back();
        tasks.push_back({ left + 1, task.first + leftCount, task.count - leftCount, task.depth + 1 });
        tasks.push_back({ left, task.first, leftCount, task.depth + 1 });
    }
    m_Nodes.shrink_to_fit();

    m_Triangles.reserve(triangles.size());
    for (const BuildTriangle& triangle : triangles) {
        const uint32* corner = &indices[3 * static_cast<size_t>(triangle.index)];
        BVHTriangle& stored = m_Triangles.emplace_back();
        stored.a = vertices[corner[0]].position;
        stored.b = vertices[corner[1]].position;
        stored.c = vertices[corner[2]].position;
        stored.index = triangle.index;
    }
}

template <bool AnyHit>
bool BVH::Traverse(const Ray& ray, RayHit& hit) const {
    if (m_Nodes.empty()) return false;

    const RayIntersector intersector(ray);
    float closest = ray.tMax;
    float tEnter;
    if (!intersector.IntersectBox(m_Nodes[0].Bounds(), closest, tEnter)) return false;

    // One waiting sibling per level at most
    struct Entry { uint32 node; float tEnter; };
    Entry stack[MAX_DEPTH];
    uint32 stackSize = 0;
    uint32 current = 0;
    bool found = false;

    while (true) {
        const BVHNode& node = m_Nodes[current];
        if (node.IsLeaf()) {
            for (uint32 i = node.first; i < node.first + node.count; ++i) {
                const BVHTriangle& triangle = m_Triangles[i];
                TriangleHit candidate;
                if (!intersector.IntersectTriangle(triangle.a, triangle.b, triangle.c, closest, candidate)) continue;
                if constexpr (AnyHit) return true;
                closest = candidate.t;
                hit = { candidate.t, triangle.index, candidate.barycentrics, candidate.frontFace };
                found = true;
            }
        } else {
            uint32 near = node.first, far = node.first + 1;
            float tNear, tFar;
            bool hitNear = intersector.IntersectBox(m_Nodes[near].Bounds(), closest, tNear);
            bool hitFar  = intersector.IntersectBox(m_Nodes[far].Bounds(), closest, tFar);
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
        if (stackSize == 0) return found;
        current = stack[--stackSize].node;
    }
}

bool BVH::Intersect(const Ray& ray, RayHit& hit) const {
    return Traverse<false>(ray, hit);
}

bool BVH::Occluded(const Ray& ray) const {
    RayHit unused;
    return Traverse<true>(ray, unused);
}

BVHStats BVH::GetStats() const {
    BVHStats stats;
    stats.triangles = static_cast<uint32>(m_Triangles.size());
    stats.nodes = static_cast<uint32>(m_Nodes.size());
    stats.memory = m_Nodes.size() * sizeof(BVHNode) + m_Triangles.size() * sizeof(BVHTriangle);
    if (m_Nodes.empty()) return stats;

    const float rootArea = GetBounds().SurfaceArea();
    std::vector<std::pair<uint32, uint32>> waiting{ { 0u, 0u } };  // Node, depth
    while (!waiting.empty()) {
        const auto [index, depth] = waiting.back();
        waiting.pop_back();
        const BVHNode& node = m_Nodes[index];
        const float visits = rootArea > 0.0f ? node.Bounds().SurfaceArea() / rootArea : 1.0f;
        stats.depth = std::max(stats.depth, depth);
        if (node.IsLeaf()) {
            ++stats.leaves;
            stats.sahCost += visits * static_cast<float>(node.count);
        } else {
            stats.sahCost += visits * NODE_COST;
            waiting.push_back({ node.first, depth + 1 });
            waiting.push_back({ node.first + 1, depth + 1 });
        }
    }
    return stats;
}

} // namespace metagfx
