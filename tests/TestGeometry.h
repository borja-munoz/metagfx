// ============================================================================
// tests/TestGeometry.h
// Generated meshes, and the brute-force search that BVH results are compared with
// ============================================================================
#pragma once

#include "TestUtils.h"
#include "metagfx/math/Intersect.h"
#include "metagfx/scene/BVH.h"
#include "metagfx/scene/Mesh.h"

#include <cmath>
#include <vector>

namespace metagfx::test {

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

inline Geometry TriangleSoup(Random& random, int count, float size) {
    Geometry geometry;
    for (int i = 0; i < count; ++i) {
        const glm::vec3 p = random.Vec3(-1.0f, 1.0f);
        geometry.Add(p, p + random.Vec3(-size, size), p + random.Vec3(-size, size));
    }
    return geometry;
}

// Shared vertices. height 0 gives a flat grid.
inline Geometry Grid(Random& random, int cells, float height) {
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

inline Geometry Sphere(int rings, int segments) {
    Geometry geometry;
    auto point = [&](int ring, int segment) {
        if (ring == 0 || ring == rings) return glm::vec3(0.0f, ring == 0 ? 1.0f : -1.0f, 0.0f);
        const float theta = 3.14159265f * ring / rings, phi = 6.2831853f * (segment % segments) / segments;
        return glm::vec3(std::sin(theta) * std::cos(phi), std::cos(theta), std::sin(theta) * std::sin(phi));
    };
    for (int ring = 0; ring < rings; ++ring) {
        for (int segment = 0; segment < segments; ++segment) {
            // At the poles, one of the two has no area
            if (ring > 0) geometry.Add(point(ring, segment), point(ring, segment + 1), point(ring + 1, segment));
            if (ring < rings - 1) geometry.Add(point(ring, segment + 1), point(ring + 1, segment + 1), point(ring + 1, segment));
        }
    }
    return geometry;
}

// Long triangles crossing the whole volume, as in architecture
inline Geometry LongThin(Random& random, int count) {
    Geometry geometry;
    for (int i = 0; i < count; ++i) {
        const glm::vec3 a = random.Vec3(-1.0f, 1.0f), b = random.Vec3(-1.0f, 1.0f);
        geometry.Add(a, b, b + random.Vec3(-0.01f, 0.01f));
    }
    return geometry;
}

// Every triangle around the same point, so no plane separates the centers
inline Geometry SameCenter(Random& random, int count) {
    Geometry geometry;
    for (int i = 0; i < count; ++i) {
        const glm::vec3 a = random.Vec3(0.1f, 1.0f);
        const float z = random.Float(-1.0f, 1.0f);
        geometry.Add(-a, glm::vec3(a.x, a.y, z * a.z), a);
    }
    return geometry;
}

inline bool BruteForce(const Geometry& geometry, const Ray& ray, RayHit& hit) {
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

} // namespace metagfx::test
