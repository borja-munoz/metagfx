// ============================================================================
// include/metagfx/math/Intersect.h
// Ray-box and ray-triangle intersection
// ============================================================================
#pragma once

#include "metagfx/math/AABB.h"
#include "metagfx/math/Ray.h"

#include <cmath>
#include <utility>

namespace metagfx {

struct TriangleHit {
    float t = 0.0f;
    glm::vec2 barycentrics{ 0.0f };  // Weights of the second and third vertex
    bool frontFace = true;           // The vertices are counter-clockwise seen from the origin
};

// Values shared by all tests of one ray
class RayIntersector {
public:
    explicit RayIntersector(const Ray& ray)
        : m_Origin(ray.origin), m_InvDirection(1.0f / ray.direction), m_TMin(ray.tMin) {
        // Z becomes the direction's largest axis, and X and Y keep the triangle's winding
        const glm::vec3 size = glm::abs(ray.direction);
        m_Z = size.x > size.y ? (size.x > size.z ? 0 : 2) : (size.y > size.z ? 1 : 2);
        m_X = (m_Z + 1) % 3;
        m_Y = (m_X + 1) % 3;
        if (ray.direction[m_Z] < 0.0f) std::swap(m_X, m_Y);

        m_Shear = glm::vec3(ray.direction[m_X], ray.direction[m_Y], 1.0f) / ray.direction[m_Z];
    }

    // Slab test. tEnter is where the ray enters the box, or tMin if it starts inside.
    bool IntersectBox(const AABB& box, float tMax, float& tEnter) const {
        // Makes up for rounding, so a hit inside the box is never missed (Ize 2013)
        constexpr float FAR_SCALE = 1.0000004f;

        float tNear = m_TMin;
        float tFar  = tMax * FAR_SCALE;
        for (int axis = 0; axis < 3; ++axis) {
            const bool negative = std::signbit(m_InvDirection[axis]);
            const float t0 = ((negative ? box.max : box.min)[axis] - m_Origin[axis]) * m_InvDirection[axis];
            const float t1 = ((negative ? box.min : box.max)[axis] - m_Origin[axis]) * m_InvDirection[axis] * FAR_SCALE;
            // A ray lying in a face gives NaN (0 * infinity). The comparisons are then false,
            // so the axis does not limit the ray.
            if (t0 > tNear) tNear = t0;
            if (t1 < tFar)  tFar  = t1;
        }
        tEnter = tNear;
        return tNear <= tFar;
    }

    // Watertight test (Woop, Benthin and Wald 2013): a ray through an edge or vertex shared by
    // several triangles hits at least one of them. Hits both sides.
    bool IntersectTriangle(const glm::vec3& a, const glm::vec3& b, const glm::vec3& c,
                           float tMax, TriangleHit& hit) const {
        const glm::vec3 pa = ToRaySpace(a), pb = ToRaySpace(b), pc = ToRaySpace(c);

        // Products of two floats are exact in double. The result for an edge is then exactly
        // opposite in the triangle on its other side, even if the compiler uses fused operations.
        const double u = Cross(pc, pb), v = Cross(pa, pc), w = Cross(pb, pa);
        if ((u < 0.0 || v < 0.0 || w < 0.0) && (u > 0.0 || v > 0.0 || w > 0.0)) return false;

        const double det = u + v + w;
        if (det == 0.0) return false;  // Degenerate, or seen edge-on

        const float t = static_cast<float>((u * pa.z + v * pb.z + w * pc.z) / det);
        if (!(t > m_TMin && t < tMax)) return false;  // Also rejects NaN

        hit.t = t;
        hit.barycentrics = glm::vec2(static_cast<float>(v / det), static_cast<float>(w / det));
        hit.frontFace = det > 0.0;
        return true;
    }

private:
    // The ray becomes the +Z axis, with t as Z
    glm::vec3 ToRaySpace(const glm::vec3& point) const {
        const glm::vec3 p = point - m_Origin;
        return glm::vec3(p[m_X] - m_Shear.x * p[m_Z], p[m_Y] - m_Shear.y * p[m_Z], m_Shear.z * p[m_Z]);
    }

    static double Cross(const glm::vec3& p, const glm::vec3& q) {
        return static_cast<double>(p.x) * q.y - static_cast<double>(p.y) * q.x;
    }

    glm::vec3 m_Origin;
    glm::vec3 m_InvDirection;
    glm::vec3 m_Shear;
    float m_TMin;
    int m_X, m_Y, m_Z;
};

} // namespace metagfx
