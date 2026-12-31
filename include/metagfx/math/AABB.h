// ============================================================================
// include/metagfx/math/AABB.h
// ============================================================================
#pragma once

#include <glm/glm.hpp>
#include <limits>

namespace metagfx {

// Axis-aligned bounding box. Empty by default, so it can be grown right away.
struct AABB {
    glm::vec3 min{  std::numeric_limits<float>::infinity() };
    glm::vec3 max{ -std::numeric_limits<float>::infinity() };

    AABB() = default;
    AABB(const glm::vec3& lower, const glm::vec3& upper) : min(lower), max(upper) {}

    bool IsEmpty() const { return min.x > max.x || min.y > max.y || min.z > max.z; }

    void Grow(const glm::vec3& point) {
        min = glm::min(min, point);
        max = glm::max(max, point);
    }

    void Grow(const AABB& box) {
        min = glm::min(min, box.min);
        max = glm::max(max, box.max);
    }

    bool Contains(const AABB& box) const {
        return glm::all(glm::lessThanEqual(min, box.min)) &&
               glm::all(glm::greaterThanEqual(max, box.max));
    }

    glm::vec3 Center() const { return 0.5f * min + 0.5f * max; }

    float SurfaceArea() const {
        if (IsEmpty()) return 0.0f;
        const glm::vec3 size = max - min;
        return 2.0f * (size.x * size.y + size.y * size.z + size.z * size.x);
    }

    // Box around the transformed box (affine transforms only)
    AABB Transformed(const glm::mat4& matrix) const {
        if (IsEmpty()) return {};
        const glm::vec3 translation(matrix[3]);
        AABB result(translation, translation);
        for (int axis = 0; axis < 3; ++axis) {
            const glm::vec3 a = glm::vec3(matrix[axis]) * min[axis];
            const glm::vec3 b = glm::vec3(matrix[axis]) * max[axis];
            result.min += glm::min(a, b);
            result.max += glm::max(a, b);
        }
        return result;
    }
};

} // namespace metagfx
