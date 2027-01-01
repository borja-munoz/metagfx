// ============================================================================
// src/scene/BVH.cpp
// ============================================================================
#include "BVHCommon.h"
#include "metagfx/scene/Mesh.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <utility>

namespace metagfx {

namespace {

constexpr int BIN_COUNT = 16;

// Relative to testing one primitive
constexpr float NODE_COST = 1.0f;

struct Split {
    int axis = -1;  // -1 = none found
    int bin = 0;    // First bin on the right side
    float cost = std::numeric_limits<float>::infinity();
};

// Maps primitive centers to bins along one axis
struct Binning {
    int axis;
    float origin, scale;

    Binning(const AABB& centers, int binAxis)
        : axis(binAxis), origin(centers.min[binAxis])
        , scale(static_cast<float>(BIN_COUNT) / (centers.max[binAxis] - centers.min[binAxis])) {}

    bool IsValid() const { return std::isfinite(scale) && scale > 0.0f; }

    int operator()(const BVHPrimitive& primitive) const {
        return std::min(static_cast<int>((primitive.center[axis] - origin) * scale), BIN_COUNT - 1);
    }
};

bool IsFinite(const glm::vec3& v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

// Levels below a node that halving it needs to reach leaves
uint32 LevelsWhenHalved(uint32 count, uint32 maxLeafSize) {
    const uint32 leaves = (count + maxLeafSize - 1) / maxLeafSize;
    return static_cast<uint32>(std::bit_width(leaves - 1));
}

// Surface area heuristic: a child is visited in proportion to its area
Split FindSplit(const BVHPrimitive* begin, const BVHPrimitive* end, const AABB& bounds, const AABB& centers) {
    Split best;
    for (int axis = 0; axis < 3; ++axis) {
        const Binning binOf(centers, axis);
        if (!binOf.IsValid()) continue;

        struct Bin { AABB bounds; uint32 count = 0; } bins[BIN_COUNT];
        for (const BVHPrimitive* primitive = begin; primitive != end; ++primitive) {
            Bin& bin = bins[binOf(*primitive)];
            bin.bounds.Grow(primitive->bounds);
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

// Splits the primitives in half along the widest axis of their centers
BVHPrimitive* SplitInHalf(BVHPrimitive* begin, BVHPrimitive* end, const AABB& centers) {
    const glm::vec3 size = centers.max - centers.min;
    const int axis = size.x > size.y ? (size.x > size.z ? 0 : 2) : (size.y > size.z ? 1 : 2);
    BVHPrimitive* middle = begin + (end - begin) / 2;
    std::nth_element(begin, middle, end, [axis](const BVHPrimitive& a, const BVHPrimitive& b) {
        return a.center[axis] < b.center[axis];
    });
    return middle;
}

} // namespace

std::vector<BVHNode> BuildHierarchy(std::vector<BVHPrimitive>& primitives, uint32 maxLeafSize, uint32 separate) {
    std::vector<BVHNode> nodes;
    if (primitives.empty()) return nodes;

    struct Task { uint32 node, first, count, depth; };
    std::vector<Task> tasks{ { 0, 0, static_cast<uint32>(primitives.size()), 0 } };
    nodes.reserve(primitives.size());
    nodes.emplace_back();

    while (!tasks.empty()) {
        const Task task = tasks.back();
        tasks.pop_back();
        BVHPrimitive* begin = primitives.data() + task.first;
        BVHPrimitive* end = begin + task.count;

        AABB bounds, centers;
        for (const BVHPrimitive* primitive = begin; primitive != end; ++primitive) {
            bounds.Grow(primitive->bounds);
            centers.Grow(primitive->center);
        }
        nodes[task.node].min = bounds.min;
        nodes[task.node].max = bounds.max;

        BVHPrimitive* middle = nullptr;
        if (task.node == 0 && separate > 0 && separate < task.count) {
            middle = begin + separate;
        } else if (task.count > 1 && task.depth + LevelsWhenHalved(task.count, maxLeafSize) < BVH::MAX_DEPTH) {
            const Split split = FindSplit(begin, end, bounds, centers);
            if (split.axis >= 0 &&
                (task.count > maxLeafSize || split.cost < static_cast<float>(task.count))) {
                const Binning binOf(centers, split.axis);
                middle = std::partition(begin, end, [&](const BVHPrimitive& primitive) {
                    return binOf(primitive) < split.bin;
                });
            }
        }
        if (!middle) {
            if (task.count <= maxLeafSize) {
                nodes[task.node].first = task.first;
                nodes[task.node].count = task.count;
                continue;
            }
            // All centers coincide, or the depth limit is near
            middle = SplitInHalf(begin, end, centers);
        }

        const uint32 left = static_cast<uint32>(nodes.size());
        const uint32 leftCount = static_cast<uint32>(middle - begin);
        nodes[task.node].first = left;
        nodes[task.node].count = 0;
        nodes.emplace_back();
        nodes.emplace_back();
        tasks.push_back({ left + 1, task.first + leftCount, task.count - leftCount, task.depth + 1 });
        tasks.push_back({ left, task.first, leftCount, task.depth + 1 });
    }
    nodes.shrink_to_fit();
    return nodes;
}

HierarchyShape MeasureHierarchy(const std::vector<BVHNode>& nodes) {
    HierarchyShape shape;
    if (nodes.empty()) return shape;

    const float rootArea = nodes[0].Bounds().SurfaceArea();
    std::vector<std::pair<uint32, uint32>> waiting{ { 0u, 0u } };  // Node, depth
    while (!waiting.empty()) {
        const auto [index, depth] = waiting.back();
        waiting.pop_back();
        const BVHNode& node = nodes[index];
        const float visits = rootArea > 0.0f ? node.Bounds().SurfaceArea() / rootArea : 1.0f;
        shape.depth = std::max(shape.depth, depth);
        if (node.IsLeaf()) {
            ++shape.leaves;
            shape.sahCost += visits * static_cast<float>(node.count);
        } else {
            shape.sahCost += visits * NODE_COST;
            waiting.push_back({ node.first, depth + 1 });
            waiting.push_back({ node.first + 1, depth + 1 });
        }
    }
    return shape;
}

uint32 BVH::Build(const std::vector<Vertex>& vertices, const std::vector<uint32>& indices) {
    m_Nodes.clear();
    m_Triangles.clear();

    const uint32 triangleCount = static_cast<uint32>(indices.size() / 3);
    std::vector<BVHPrimitive> triangles;
    triangles.reserve(triangleCount);
    for (uint32 i = 0; i < triangleCount; ++i) {
        const uint32 *corner = &indices[3 * static_cast<size_t>(i)];
        if (std::max({ corner[0], corner[1], corner[2] }) >= vertices.size()) continue;

        const glm::vec3 &a = vertices[corner[0]].position, &b = vertices[corner[1]].position,
                        &c = vertices[corner[2]].position;
        if (!IsFinite(a) || !IsFinite(b) || !IsFinite(c)) continue;
        // In double, so tiny triangles do not underflow
        if (glm::cross(glm::dvec3(b) - glm::dvec3(a), glm::dvec3(c) - glm::dvec3(a)) == glm::dvec3(0.0)) continue;

        BVHPrimitive& triangle = triangles.emplace_back();
        triangle.bounds.Grow(a);
        triangle.bounds.Grow(b);
        triangle.bounds.Grow(c);
        triangle.center = triangle.bounds.Center();
        triangle.index = i;
    }
    m_Nodes = BuildHierarchy(triangles, MAX_LEAF_TRIANGLES);

    m_Triangles.reserve(triangles.size());
    for (const BVHPrimitive& triangle : triangles) {
        const uint32* corner = &indices[3 * static_cast<size_t>(triangle.index)];
        BVHTriangle& stored = m_Triangles.emplace_back();
        stored.a = vertices[corner[0]].position;
        stored.b = vertices[corner[1]].position;
        stored.c = vertices[corner[2]].position;
        stored.index = triangle.index;
    }
    return triangleCount - static_cast<uint32>(m_Triangles.size());
}

template <bool AnyHit>
bool BVH::Traverse(const Ray& ray, RayHit& hit) const {
    const RayIntersector intersector(ray);
    float closest = ray.tMax;
    bool found = false;
    TraverseHierarchy(m_Nodes, intersector, closest, [&](uint32 first, uint32 count) {
        for (uint32 i = first; i < first + count; ++i) {
            const BVHTriangle& triangle = m_Triangles[i];
            TriangleHit candidate;
            if (!intersector.IntersectTriangle(triangle.a, triangle.b, triangle.c, closest, candidate)) continue;
            found = true;
            if constexpr (AnyHit) return true;
            closest = candidate.t;
            hit = { candidate.t, triangle.index, candidate.barycentrics, candidate.frontFace };
        }
        return false;
    });
    return found;
}

bool BVH::Intersect(const Ray& ray, RayHit& hit) const {
    return Traverse<false>(ray, hit);
}

bool BVH::Occluded(const Ray& ray) const {
    RayHit unused;
    return Traverse<true>(ray, unused);
}

BVHStats BVH::GetStats() const {
    const HierarchyShape shape = MeasureHierarchy(m_Nodes);
    BVHStats stats;
    stats.triangles = static_cast<uint32>(m_Triangles.size());
    stats.nodes = static_cast<uint32>(m_Nodes.size());
    stats.leaves = shape.leaves;
    stats.depth = shape.depth;
    stats.sahCost = shape.sahCost;
    stats.memory = m_Nodes.size() * sizeof(BVHNode) + m_Triangles.size() * sizeof(BVHTriangle);
    return stats;
}

} // namespace metagfx
