// ============================================================================
// tests/TestUtils.h
// ============================================================================
#pragma once

#include "metagfx/math/Ray.h"

#include <random>

namespace metagfx::test {

inline Ray MakeRay(const glm::vec3& origin, const glm::vec3& direction, float tMin = 0.0f,
                   float tMax = std::numeric_limits<float>::infinity()) {
    Ray ray;
    ray.origin = origin;
    ray.direction = direction;
    ray.tMin = tMin;
    ray.tMax = tMax;
    return ray;
}

// Same values on every run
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

} // namespace metagfx::test
