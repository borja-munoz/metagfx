#include "Test.h"
#include "TestUtils.h"
#include "metagfx/math/Intersect.h"
#include "metagfx/scene/BVH.h"
#include "metagfx/scene/Mesh.h"

#include <algorithm>

using namespace metagfx;
using test::MakeRay;
using test::Random;

namespace {

constexpr float INF = std::numeric_limits<float>::infinity();

struct Geometry {
    std::vector<Vertex> vertices;
    std::vector<uint32> indices;

    void Add(const glm::vec3& a, const glm::vec3& b, const glm::vec3& c) {
        for (const glm::vec3& position : { a, b, c }) {
            indices.push_back(static_cast<uint32>(vertices.size()));
            vertices.push_back(Vertex(position, glm::vec3(0.0f), glm::vec2(0.0f)));
        }
    }
};

Geometry TriangleSoup(Random& random, int count, float size) {
    Geometry geometry;
    for (int i = 0; i < count; ++i) {
        const glm::vec3 p = random.Vec3(-1.0f, 1.0f);
        geometry.Add(p, p + random.Vec3(-size, size), p + random.Vec3(-size, size));
    }
    return geometry;
}

// Shared vertices. height 0 gives a flat grid.
Geometry Grid(Random& random, int cells, float height) {
    Geometry geometry;
    for (int z = 0; z <= cells; ++z) {
        for (int x = 0; x <= cells; ++x) {
            const glm::vec3 p(2.0f * x / cells - 1.0f, height * random.Float(-1.0f, 1.0f), 2.0f * z / cells - 1.0f);
            geometry.vertices.push_back(Vertex(p, glm::vec3(0.0f), glm::vec2(0.0f)));
        }
    }
    const uint32 row = static_cast<uint32>(cells) + 1;
    for (uint32 z = 0; z + 1 < row; ++z) {
        for (uint32 x = 0; x + 1 < row; ++x) {
            const uint32 a = z * row + x;
            for (uint32 index : { a, a + row, a + 1, a + 1, a + row, a + row + 1 }) geometry.indices.push_back(index);
        }
    }
    return geometry;
}

Geometry Sphere(int rings, int segments) {
    Geometry geometry;
    auto point = [&](int ring, int segment) {
        if (ring == 0 || ring == rings) return glm::vec3(0.0f, ring == 0 ? 1.0f : -1.0f, 0.0f);
        const float theta = 3.14159265f * ring / rings, phi = 6.2831853f * (segment % segments) / segments;
        return glm::vec3(std::sin(theta) * std::cos(phi), std::cos(theta), std::sin(theta) * std::sin(phi));
    };
    for (int ring = 0; ring < rings; ++ring) {
        for (int segment = 0; segment < segments; ++segment) {
            geometry.Add(point(ring, segment), point(ring, segment + 1), point(ring + 1, segment));
            geometry.Add(point(ring, segment + 1), point(ring + 1, segment + 1), point(ring + 1, segment));
        }
    }
    return geometry;
}

// Long triangles crossing the whole volume, as in architecture
Geometry LongThin(Random& random, int count) {
    Geometry geometry;
    for (int i = 0; i < count; ++i) {
        const glm::vec3 a = random.Vec3(-1.0f, 1.0f), b = random.Vec3(-1.0f, 1.0f);
        geometry.Add(a, b, b + random.Vec3(-0.01f, 0.01f));
    }
    return geometry;
}

// Every triangle around the same point, so no plane separates the centers
Geometry SameCenter(Random& random, int count) {
    Geometry geometry;
    for (int i = 0; i < count; ++i) {
        const glm::vec3 a = random.Vec3(0.1f, 1.0f);
        const float z = random.Float(-1.0f, 1.0f);
        geometry.Add(-a, glm::vec3(a.x, a.y, z * a.z), a);
    }
    return geometry;
}

bool BruteForce(const Geometry& geometry, const Ray& ray, RayHit& hit) {
    const RayIntersector intersector(ray);
    float closest = ray.tMax;
    bool found = false;
    for (uint32 i = 0; i < geometry.indices.size() / 3; ++i) {
        TriangleHit candidate;
        if (intersector.IntersectTriangle(geometry.vertices[geometry.indices[3 * i]].position,
                                          geometry.vertices[geometry.indices[3 * i + 1]].position,
                                          geometry.vertices[geometry.indices[3 * i + 2]].position, closest, candidate)) {
            closest = candidate.t;
            hit = { candidate.t, i, candidate.barycentrics, candidate.frontFace };
            found = true;
        }
    }
    return found;
}

// Returns how many of the rays hit
int CompareWithBruteForce(const Geometry& geometry, const BVH& bvh, const std::vector<Ray>& rays) {
    int hits = 0;
    for (const Ray& ray : rays) {
        RayHit expected, actual;
        const bool expectHit = BruteForce(geometry, ray, expected);
        const bool hit = bvh.Intersect(ray, actual);
        CHECK(hit == expectHit);
        CHECK(bvh.Occluded(ray) == expectHit);
        if (!hit || !expectHit) continue;
        ++hits;

        CHECK(actual.t == expected.t);
        // Another triangle may be just as close, but the result has to describe the one it names
        TriangleHit named;
        CHECK(RayIntersector(ray).IntersectTriangle(geometry.vertices[geometry.indices[3 * actual.triangle]].position,
                                                    geometry.vertices[geometry.indices[3 * actual.triangle + 1]].position,
                                                    geometry.vertices[geometry.indices[3 * actual.triangle + 2]].position,
                                                    INF, named));
        CHECK(named.t == actual.t && named.barycentrics == actual.barycentrics && named.frontFace == actual.frontFace);
    }
    return hits;
}

std::vector<Ray> RandomRays(Random& random, int count) {
    std::vector<Ray> rays;
    for (int i = 0; i < count; ++i) {
        const glm::vec3 origin = random.Vec3(-2.0f, 2.0f);
        Ray ray = MakeRay(origin, random.Vec3(-1.0f, 1.0f) - origin);
        if (i % 4 == 1) ray.tMax = random.Float(0.1f, 2.0f);
        if (i % 4 == 2) ray.tMin = random.Float(0.1f, 1.5f);
        if (i % 4 == 3) {  // Along an axis
            const int axis = i / 4 % 3;
            ray.origin[axis] = i % 8 < 4 ? -2.0f : 2.0f;
            ray.direction = glm::vec3(0.0f);
            ray.direction[axis] = -ray.origin[axis];
        }
        rays.push_back(ray);
    }
    return rays;
}

void CheckStructure(const BVH& bvh, uint32 expectedTriangles) {
    const auto& nodes = bvh.GetNodes();
    const auto& triangles = bvh.GetTriangles();
    CHECK(triangles.size() == expectedTriangles);

    std::vector<int> triangleUses(triangles.size(), 0), nodeUses(nodes.size(), 0);
    if (!nodes.empty()) ++nodeUses[0];
    for (size_t i = 0; i < nodes.size(); ++i) {
        const BVHNode& node = nodes[i];
        if (node.IsLeaf()) {
            CHECK(node.count <= BVH::MAX_LEAF_TRIANGLES);
            CHECK(node.first + node.count <= triangles.size());
            for (uint32 t = node.first; t < node.first + node.count && t < triangles.size(); ++t) {
                ++triangleUses[t];
                AABB box;
                box.Grow(triangles[t].a);
                box.Grow(triangles[t].b);
                box.Grow(triangles[t].c);
                CHECK(node.Bounds().Contains(box));
            }
        } else {
            CHECK(node.first > i && node.first + 1 < nodes.size());
            for (uint32 child = node.first; child <= node.first + 1 && child < nodes.size(); ++child) {
                ++nodeUses[child];
                CHECK(node.Bounds().Contains(nodes[child].Bounds()));
            }
        }
    }
    CHECK(std::all_of(triangleUses.begin(), triangleUses.end(), [](int uses) { return uses == 1; }));
    CHECK(std::all_of(nodeUses.begin(), nodeUses.end(), [](int uses) { return uses == 1; }));

    std::vector<uint32> indices;
    for (const BVHTriangle& triangle : triangles) indices.push_back(triangle.index);
    std::sort(indices.begin(), indices.end());
    CHECK(std::adjacent_find(indices.begin(), indices.end()) == indices.end());

    const BVHStats stats = bvh.GetStats();
    CHECK(stats.depth <= BVH::MAX_DEPTH);
    CHECK(stats.nodes == nodes.size() && stats.triangles == triangles.size());
    CHECK(nodes.empty() || stats.nodes == 2 * stats.leaves - 1);
}

void CheckGeometry(const Geometry& geometry, Random& random, int rayCount) {
    BVH bvh;
    bvh.Build(geometry.vertices, geometry.indices);
    CheckStructure(bvh, static_cast<uint32>(geometry.indices.size() / 3));
    const int hits = CompareWithBruteForce(geometry, bvh, RandomRays(random, rayCount));
    CHECK(hits > rayCount / 20);  // Otherwise the comparison says little
}

} // namespace

TEST(BVH_SmallSoup) {
    Random random;
    for (int count = 1; count <= 40; ++count) CheckGeometry(TriangleSoup(random, count, 2.0f), random, 200);
}

TEST(BVH_LargeSoup) {
    Random random;
    CheckGeometry(TriangleSoup(random, 5000, 0.2f), random, 2000);
}

TEST(BVH_Grid) {
    Random random;
    CheckGeometry(Grid(random, 50, 0.1f), random, 2000);
    CheckGeometry(Grid(random, 50, 0.0f), random, 2000);  // All boxes are flat
}

TEST(BVH_Sphere) {
    Random random;
    const Geometry sphere = Sphere(40, 60);
    BVH bvh;
    bvh.Build(sphere.vertices, sphere.indices);
    CheckStructure(bvh, 2 * 39 * 60);  // Half the triangles at the poles have no area
    CompareWithBruteForce(sphere, bvh, RandomRays(random, 2000));

    // No ray may escape from the inside, even when aimed at a vertex
    int escaped = 0;
    for (const Vertex& vertex : sphere.vertices) {
        const glm::vec3 origin = random.Vec3(-0.5f, 0.5f);
        escaped += !bvh.Occluded(MakeRay(origin, vertex.position - origin));
    }
    CHECK(escaped == 0);
}

TEST(BVH_LongThin) {
    Random random;
    Geometry geometry = LongThin(random, 2000);
    for (int i = 0; i < 10; ++i) geometry.Add(random.Vec3(-1, 1), random.Vec3(-1, 1), random.Vec3(-1, 1));
    CheckGeometry(geometry, random, 2000);
}

TEST(BVH_Overlapping) {
    Random random;
    CheckGeometry(SameCenter(random, 500), random, 1000);

    Geometry copies;
    for (int i = 0; i < 300; ++i) copies.Add({ -1, -1, 0 }, { 1, -1, 0 }, { 0, 1, 0 });
    CheckGeometry(copies, random, 500);
}

// Each split by area would only cut off the largest triangle, making a list rather than a tree
TEST(BVH_DepthIsLimited) {
    Random random;
    Geometry geometry;
    float scale = 1e18f;
    for (int i = 0; i < 400; ++i, scale *= 0.8f) {
        geometry.Add({ scale, 0, 0 }, { scale, 0.1f * scale, 0 }, { scale, 0, 0.1f * scale });
    }
    BVH bvh;
    bvh.Build(geometry.vertices, geometry.indices);
    CheckStructure(bvh, 400);
    CHECK(bvh.GetStats().depth > 20);  // The case really is a bad one

    std::vector<Ray> rays;
    for (int i = 0; i < 400; i += 7) {
        const float x = geometry.vertices[3 * static_cast<size_t>(i)].position.x;
        rays.push_back(MakeRay({ 1.01f * x, 0.02f * x, 0.02f * x }, { -1, 0, 0 }));
        rays.push_back(MakeRay({ 0.99f * x, 0.02f * x, 0.02f * x }, { 1, 0, 0 }));
        rays.push_back(MakeRay({ 0, 0, 0 }, { 1, 0.01f, 0.02f }));
    }
    CHECK(CompareWithBruteForce(geometry, bvh, rays) > 100);
}

TEST(BVH_ExtremeCoordinates) {
    Random random;
    for (float scale : { 1e-15f, 1e-3f, 1e6f, 1e15f }) {
        Geometry geometry = TriangleSoup(random, 300, 0.5f);
        for (Vertex& vertex : geometry.vertices) vertex.position *= scale;
        std::vector<Ray> rays = RandomRays(random, 300);
        for (Ray& ray : rays) {
            ray.origin *= scale;
            ray.direction *= scale;
        }
        BVH bvh;
        bvh.Build(geometry.vertices, geometry.indices);
        CheckStructure(bvh, 300);
        CHECK(CompareWithBruteForce(geometry, bvh, rays) > 50);
    }

    // Sizes overflow, but the tree must still be valid
    Geometry huge = TriangleSoup(random, 100, 0.5f);
    for (Vertex& vertex : huge.vertices) vertex.position *= 2e38f;
    BVH bvh;
    bvh.Build(huge.vertices, huge.indices);
    CheckStructure(bvh, 100);
}

TEST(BVH_InvalidInput) {
    const Ray ray = MakeRay({ 0.25f, 0.25f, 3 }, { 0, 0, -1 });
    RayHit hit;
    BVH bvh;
    CHECK(bvh.IsEmpty() && !bvh.Intersect(ray, hit) && !bvh.Occluded(ray));
    bvh.Build({}, {});
    CHECK(bvh.IsEmpty() && bvh.GetBounds().IsEmpty() && !bvh.Occluded(ray));

    Geometry geometry;
    const float nan = std::numeric_limits<float>::quiet_NaN();
    geometry.Add({ 0, 0, 2 }, { 1, 0, 2 }, { 0, nan, 2 });
    geometry.Add({ 0, 0, 1 }, { INF, 0, 1 }, { 0, 1, 1 });
    geometry.Add({ 0, 0, 1 }, { 1, 1, 1 }, { 2, 2, 1 });  // On one line
    bvh.Build(geometry.vertices, geometry.indices);
    CHECK(bvh.IsEmpty());

    geometry.Add({ 0, 0, 0 }, { 1, 0, 0 }, { 0, 1, 0 });
    for (uint32 index : { 0u, 1u, 9999u }) geometry.indices.push_back(index);
    geometry.indices.push_back(0);  // Half a triangle
    bvh.Build(geometry.vertices, geometry.indices);
    CheckStructure(bvh, 1);
    CHECK(bvh.Intersect(ray, hit) && hit.triangle == 3 && hit.t == 3.0f);
}
