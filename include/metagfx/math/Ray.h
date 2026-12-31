// ============================================================================
// include/metagfx/math/Ray.h
// ============================================================================
#pragma once

#include <glm/glm.hpp>
#include <limits>

namespace metagfx {

// Hits count when tMin < t < tMax. The direction does not have to be normalized: t is
// measured in multiples of it, so t is unchanged when a ray is transformed into another space.
struct Ray {
    glm::vec3 origin{ 0.0f };
    glm::vec3 direction{ 0.0f, 0.0f, -1.0f };
    float tMin = 0.0f;  // Must not be negative
    float tMax = std::numeric_limits<float>::infinity();

    glm::vec3 At(float t) const { return origin + t * direction; }

    Ray Transformed(const glm::mat4& matrix) const {
        Ray ray = *this;
        ray.origin    = glm::vec3(matrix * glm::vec4(origin, 1.0f));
        ray.direction = glm::vec3(matrix * glm::vec4(direction, 0.0f));
        return ray;
    }
};

} // namespace metagfx
