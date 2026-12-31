#include "Test.h"
#include "metagfx/math/Intersect.h"

#include <glm/gtc/matrix_transform.hpp>
#include <array>
#include <random>

using namespace metagfx;

namespace {

constexpr float INF = std::numeric_limits<float>::infinity();

const glm::vec3 A(0.0f, 0.0f, 0.0f), B(1.0f, 0.0f, 0.0f), C(0.0f, 1.0f, 0.0f);  // Faces +Z

Ray MakeRay(const glm::vec3& origin, const glm::vec3& direction, float tMin = 0.0f, float tMax = INF) {
    Ray ray;
    ray.origin = origin;
    ray.direction = direction;
    ray.tMin = tMin;
    ray.tMax = tMax;
    return ray;
}

bool HitsBox(const Ray& ray, const AABB& box, float* tEnter = nullptr) {
    float t = 0.0f;
    const bool hit = RayIntersector(ray).IntersectBox(box, ray.tMax, t);
    if (tEnter) *tEnter = t;
    return hit;
}

bool HitsTriangle(const Ray& ray, const glm::vec3& a, const glm::vec3& b, const glm::vec3& c,
                  TriangleHit* result = nullptr) {
    TriangleHit hit;
    const bool found = RayIntersector(ray).IntersectTriangle(a, b, c, ray.tMax, hit);
    if (result) *result = hit;
    return found;
}

bool Near(float a, float b, float tolerance = 1e-5f) { return std::abs(a - b) <= tolerance; }

class Random {
public:
    float Float(float low, float high) { return std::uniform_real_distribution<float>(low, high)(m_Engine); }
    glm::vec3 Vec3(float low, float high) {
        const float x = Float(low, high), y = Float(low, high), z = Float(low, high);
        return { x, y, z };
    }

private:
    std::mt19937 m_Engine{ 12345 };
};

} // namespace

// ── AABB ────────────────────────────────────────────────────────────────────

TEST(AABB_EmptyAndGrow) {
    AABB box;
    CHECK(box.IsEmpty());
    CHECK(box.SurfaceArea() == 0.0f);
    CHECK(box.Transformed(glm::mat4(2.0f)).IsEmpty());

    box.Grow(glm::vec3(1.0f, 2.0f, 3.0f));
    CHECK(!box.IsEmpty());
    CHECK(box.SurfaceArea() == 0.0f);

    box.Grow(AABB(glm::vec3(0.0f), glm::vec3(1.0f)));
    CHECK(box.min == glm::vec3(0.0f) && box.max == glm::vec3(1.0f, 2.0f, 3.0f));
    CHECK(box.SurfaceArea() == 22.0f);
    CHECK(box.Center() == glm::vec3(0.5f, 1.0f, 1.5f));
    CHECK(box.Contains(AABB(glm::vec3(0.0f), glm::vec3(1.0f))));
    CHECK(!box.Contains(AABB(glm::vec3(0.0f), glm::vec3(1.5f))));

    box.Grow(AABB());
    CHECK(box.max == glm::vec3(1.0f, 2.0f, 3.0f));
}

TEST(AABB_TransformedMatchesCorners) {
    Random random;
    for (int i = 0; i < 200; ++i) {
        AABB box;
        box.Grow(random.Vec3(-5.0f, 5.0f));
        box.Grow(random.Vec3(-5.0f, 5.0f));
        glm::mat4 matrix = glm::translate(glm::mat4(1.0f), random.Vec3(-3.0f, 3.0f));
        matrix = glm::rotate(matrix, random.Float(-3.0f, 3.0f), glm::normalize(random.Vec3(0.1f, 1.0f)));
        matrix = glm::scale(matrix, random.Vec3(-2.0f, 2.0f));

        AABB expected;
        for (int corner = 0; corner < 8; ++corner) {
            const glm::vec3 point((corner & 1) ? box.max.x : box.min.x, (corner & 2) ? box.max.y : box.min.y,
                                  (corner & 4) ? box.max.z : box.min.z);
            expected.Grow(glm::vec3(matrix * glm::vec4(point, 1.0f)));
        }
        const AABB actual = box.Transformed(matrix);
        for (int axis = 0; axis < 3; ++axis) {
            CHECK(Near(actual.min[axis], expected.min[axis], 1e-4f));
            CHECK(Near(actual.max[axis], expected.max[axis], 1e-4f));
        }
    }
}

// ── Ray-box ─────────────────────────────────────────────────────────────────

TEST(Box_HitMissAndEnterDistance) {
    const AABB box(glm::vec3(-1.0f), glm::vec3(1.0f));
    float t = 0.0f;
    CHECK(HitsBox(MakeRay({ 0, 0, 5 }, { 0, 0, -1 }), box, &t) && t == 4.0f);
    CHECK(HitsBox(MakeRay({ 0, 0, 5 }, { 0, 0, -2 }), box, &t) && t == 2.0f);
    CHECK(!HitsBox(MakeRay({ 0, 0, 5 }, { 0, 0, 1 }), box));   // Behind
    CHECK(!HitsBox(MakeRay({ 3, 0, 5 }, { 0, 0, -1 }), box));  // Beside
    CHECK(HitsBox(MakeRay({ -4, -4, -4 }, { 1, 1, 1 }), box, &t) && t == 3.0f);
}

TEST(Box_StartingInside) {
    const AABB box(glm::vec3(-1.0f), glm::vec3(1.0f));
    Random random;
    for (int i = 0; i < 200; ++i) {
        float t = -1.0f;
        CHECK(HitsBox(MakeRay(random.Vec3(-0.9f, 0.9f), random.Vec3(-1.0f, 1.0f)), box, &t) && t == 0.0f);
    }
}

TEST(Box_RespectsLimits) {
    const AABB box(glm::vec3(-1.0f), glm::vec3(1.0f));
    CHECK(!HitsBox(MakeRay({ 0, 0, 5 }, { 0, 0, -1 }, 0.0f, 3.0f), box));
    CHECK(HitsBox(MakeRay({ 0, 0, 5 }, { 0, 0, -1 }, 0.0f, 4.5f), box));
    CHECK(!HitsBox(MakeRay({ 0, 0, 5 }, { 0, 0, -1 }, 7.0f), box));
    CHECK(HitsBox(MakeRay({ 0, 0, 5 }, { 0, 0, -1 }, 5.0f), box));
}

TEST(Box_AxisParallelRayInFace) {
    const AABB box(glm::vec3(-1.0f), glm::vec3(1.0f));
    // Every axis, both faces, and both signs of a zero direction component
    for (int axis = 0; axis < 3; ++axis) {
        for (float face : { -1.0f, 1.0f }) {
            for (float zero : { 0.0f, -0.0f }) {
                for (float sign : { -1.0f, 1.0f }) {
                    const int other = (axis + 1) % 3;
                    glm::vec3 origin(0.0f), direction(zero);
                    origin[other] = face;
                    origin[axis] = -5.0f * sign;
                    direction[axis] = sign;
                    CHECK(HitsBox(MakeRay(origin, direction), box));
                    origin[other] = face * 1.001f;
                    CHECK(!HitsBox(MakeRay(origin, direction), box));
                }
            }
        }
    }
}

TEST(Box_Flat) {
    const AABB box(glm::vec3(-1.0f, 0.0f, -1.0f), glm::vec3(1.0f, 0.0f, 1.0f));
    CHECK(HitsBox(MakeRay({ 0, 2, 0 }, { 0, -1, 0 }), box));
    CHECK(HitsBox(MakeRay({ -3, 0, 0 }, { 1, 0, 0 }), box));   // In its plane
    CHECK(!HitsBox(MakeRay({ -3, 1, 0 }, { 1, 0, 0 }), box));
}

// ── Ray-triangle ────────────────────────────────────────────────────────────

TEST(Triangle_DistanceBarycentricsAndSide) {
    TriangleHit hit;
    CHECK(HitsTriangle(MakeRay({ 0.25f, 0.5f, 3 }, { 0, 0, -1 }), A, B, C, &hit));
    CHECK(hit.t == 3.0f && Near(hit.barycentrics.x, 0.25f) && Near(hit.barycentrics.y, 0.5f));
    CHECK(hit.frontFace);

    CHECK(HitsTriangle(MakeRay({ 0.25f, 0.5f, -3 }, { 0, 0, 2 }), A, B, C, &hit));
    CHECK(hit.t == 1.5f && Near(hit.barycentrics.x, 0.25f) && Near(hit.barycentrics.y, 0.5f));
    CHECK(!hit.frontFace);

    CHECK(!HitsTriangle(MakeRay({ 0.75f, 0.75f, 3 }, { 0, 0, -1 }), A, B, C));
    CHECK(!HitsTriangle(MakeRay({ 0.25f, 0.25f, 3 }, { 0, 0, 1 }), A, B, C));   // Behind
    CHECK(!HitsTriangle(MakeRay({ -1, 0.25f, 0 }, { 1, 0, 0 }), A, B, C));      // Edge-on
}

TEST(Triangle_LimitsAreExclusive) {
    const glm::vec3 origin(0.25f, 0.25f, 2.0f), down(0.0f, 0.0f, -1.0f);
    CHECK(!HitsTriangle(MakeRay(origin, down, 0.0f, 2.0f), A, B, C));
    CHECK(HitsTriangle(MakeRay(origin, down, 0.0f, 2.001f), A, B, C));
    CHECK(!HitsTriangle(MakeRay(origin, down, 2.0f), A, B, C));
    CHECK(HitsTriangle(MakeRay(origin, down, 1.999f), A, B, C));
    CHECK(!HitsTriangle(MakeRay({ 0.25f, 0.25f, 0 }, down), A, B, C));  // Starts on the surface
}

TEST(Triangle_DegenerateAndInvalid) {
    const Ray ray = MakeRay({ 0.5f, 0, 3 }, { 0, 0, -1 });
    const float nan = std::numeric_limits<float>::quiet_NaN();
    CHECK(!HitsTriangle(ray, A, A, A));
    CHECK(!HitsTriangle(ray, A, B, B));
    CHECK(!HitsTriangle(ray, A, B, 0.5f * (A + B)));  // All on one line, under the ray
    CHECK(!HitsTriangle(ray, A, B, glm::vec3(nan)));
    CHECK(!HitsTriangle(ray, A, B, glm::vec3(0.0f, INF, 0.0f)));
    CHECK(!HitsTriangle(MakeRay({ 0.25f, 0.25f, 3 }, glm::vec3(0.0f)), A, B, C));
}

TEST(Triangle_RandomHitsMatchConstruction) {
    Random random;
    for (int i = 0; i < 20000; ++i) {
        const glm::vec3 a = random.Vec3(-1, 1), b = random.Vec3(-1, 1), c = random.Vec3(-1, 1);
        const glm::vec3 normal = glm::cross(b - a, c - a);
        const glm::vec3 origin = random.Vec3(-5, 5);
        float u = random.Float(0, 1), v = random.Float(0, 1);
        if (u + v > 1.0f) { u = 1.0f - u; v = 1.0f - v; }
        const glm::vec3 direction = random.Float(0.2f, 3.0f) * ((1.0f - u - v) * a + u * b + v * c - origin);
        // Leave out slivers, grazing angles and edges, where rounding decides the outcome
        if (glm::length(normal) < 0.1f || std::min({ u, v, 1.0f - u - v }) < 0.01f ||
            std::abs(glm::dot(glm::normalize(normal), glm::normalize(direction))) < 0.1f) continue;

        TriangleHit hit;
        const Ray ray = MakeRay(origin, direction);
        CHECK(HitsTriangle(ray, a, b, c, &hit));
        CHECK(Near(hit.barycentrics.x, u, 1e-3f) && Near(hit.barycentrics.y, v, 1e-3f));
        CHECK(glm::length(ray.At(hit.t) - ((1.0f - u - v) * a + u * b + v * c)) < 1e-3f);
        CHECK(hit.frontFace == (glm::dot(normal, direction) < 0.0f));

        const glm::vec3 outside = a - 0.2f * (b - a) - 0.2f * (c - a);
        CHECK(!HitsTriangle(MakeRay(origin, outside - origin), a, b, c));
    }
}

// Whole-number coordinates, so the ray meets the edge or vertex without any rounding
TEST(Triangle_ExactEdgesAndVertices) {
    const glm::vec3 a(0, 0, 0), b(2, 0, 0), c(0, 2, 0), d(2, 2, 0);
    for (const glm::vec3& point : { glm::vec3(1, 1, 0), b, c }) {  // On the shared edge b-c
        const Ray ray = MakeRay(point + glm::vec3(0, 0, 4), { 0, 0, -1 });
        CHECK(HitsTriangle(ray, a, b, c));
        CHECK(HitsTriangle(ray, b, d, c));
    }
    CHECK(HitsTriangle(MakeRay({ 1, 0, 4 }, { 0, 0, -1 }), a, b, c));
    CHECK(!HitsTriangle(MakeRay({ 3, 0, 4 }, { 0, 0, -1 }), a, b, c));  // On the edge's line, past its end
}

// Rays from inside a closed mesh, aimed exactly at its vertices and edges, must never escape.
// Each triangle must also be found through its own bounding box.
TEST(Triangle_ClosedMeshIsWatertight) {
    constexpr int RINGS = 24, SEGMENTS = 32;
    Random random;
    std::vector<glm::vec3> points;
    for (int ring = 0; ring <= RINGS; ++ring) {
        for (int segment = 0; segment < SEGMENTS; ++segment) {
            const float theta = 3.14159265f * ring / RINGS, phi = 6.2831853f * segment / SEGMENTS;
            const bool pole = ring == 0 || ring == RINGS;
            const float radius = pole ? 1.0f : random.Float(0.8f, 1.2f);
            points.push_back(pole ? glm::vec3(0, ring ? -1 : 1, 0)
                                  : radius * glm::vec3(std::sin(theta) * std::cos(phi), std::cos(theta),
                                                       std::sin(theta) * std::sin(phi)));
        }
    }
    std::vector<std::array<int, 3>> triangles;
    for (int ring = 0; ring < RINGS; ++ring) {
        for (int segment = 0; segment < SEGMENTS; ++segment) {
            const int next = (segment + 1) % SEGMENTS;
            const int a = ring * SEGMENTS + segment, b = ring * SEGMENTS + next;
            const int c = a + SEGMENTS, d = b + SEGMENTS;
            triangles.push_back({ a, b, c });
            triangles.push_back({ b, d, c });
        }
    }

    int escaped = 0, missedByBox = 0, rays = 0;
    auto shoot = [&](const glm::vec3& target) {
        for (int i = 0; i < 2; ++i) {
            const glm::vec3 origin = random.Vec3(-0.3f, 0.3f);
            const RayIntersector ray(MakeRay(origin, target - origin));
            bool found = false;
            for (const auto& triangle : triangles) {
                const glm::vec3 &a = points[triangle[0]], &b = points[triangle[1]], &c = points[triangle[2]];
                TriangleHit hit;
                if (!ray.IntersectTriangle(a, b, c, INF, hit)) continue;
                found = true;
                AABB box;
                box.Grow(a);
                box.Grow(b);
                box.Grow(c);
                float t;
                missedByBox += !ray.IntersectBox(box, INF, t);
            }
            escaped += !found;
            ++rays;
        }
    };
    for (const auto& triangle : triangles) {
        for (int i = 0; i < 3; ++i) {
            const glm::vec3 &p = points[triangle[i]], &q = points[triangle[(i + 1) % 3]];
            shoot(p);
            shoot(glm::mix(p, q, random.Float(0.0f, 1.0f)));
        }
    }
    CHECK(rays > 10000);
    CHECK(escaped == 0);
    CHECK(missedByBox == 0);
}

TEST(Ray_TransformKeepsDistance) {
    glm::mat4 matrix = glm::translate(glm::mat4(1.0f), glm::vec3(3, -2, 1));
    matrix = glm::rotate(matrix, 0.7f, glm::normalize(glm::vec3(1, 2, 3)));
    matrix = glm::scale(matrix, glm::vec3(2.0f, 0.5f, -3.0f));  // Mirrored

    const Ray local = MakeRay({ 0.2f, 0.3f, 4 }, { 0, 0, -1 });
    TriangleHit hit;
    CHECK(HitsTriangle(local, A, B, C, &hit));
    const Ray back = local.Transformed(matrix).Transformed(glm::inverse(matrix));
    TriangleHit transformed;
    CHECK(HitsTriangle(back, A, B, C, &transformed) && Near(hit.t, transformed.t, 1e-4f));

    auto world = [&](const glm::vec3& p) { return glm::vec3(matrix * glm::vec4(p, 1.0f)); };
    CHECK(HitsTriangle(local.Transformed(matrix), world(A), world(B), world(C), &transformed));
    CHECK(Near(hit.t, transformed.t, 1e-4f));
}
