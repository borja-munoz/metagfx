// ============================================================================
// src/scene/PlanarMirror.cpp
// ============================================================================
#include "metagfx/scene/PlanarMirror.h"
#include "metagfx/scene/Material.h"
#include "metagfx/scene/Model.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace metagfx {

PlanarMirror FitPlanarMirror(const std::vector<Vertex>& vertices,
                             const std::vector<uint32_t>& indices) {
    constexpr float kMaxThickness   = 0.02f;   // Relative to the bounding box diagonal
    constexpr float kParallelCosine = 0.999f;  // About 2.5 degrees
    constexpr float kMinFlatArea    = 0.8f;    // Share of the area on the front and back faces

    PlanarMirror mirror;

    auto areaVector = [&](size_t i) {
        const glm::vec3& a = vertices[indices[i]].position;
        const glm::vec3& b = vertices[indices[i + 1]].position;
        const glm::vec3& c = vertices[indices[i + 2]].position;
        return 0.5f * glm::cross(b - a, c - a);
    };

    // Orient every triangle to the same hemisphere so front and back faces add up
    size_t largest = 0;
    float largestArea = 0.0f;
    for (size_t i = 0; i + 2 < indices.size(); i += 3) {
        float area = glm::length(areaVector(i));
        if (area > largestArea) {
            largestArea = area;
            largest = i;
        }
    }
    if (largestArea <= 0.0f) return mirror;

    const glm::vec3 reference = areaVector(largest);
    glm::vec3 sum(0.0f);
    for (size_t i = 0; i + 2 < indices.size(); i += 3) {
        glm::vec3 v = areaVector(i);
        sum += glm::dot(v, reference) < 0.0f ? -v : v;
    }
    if (glm::length(sum) <= 0.0f) return mirror;
    mirror.normal = glm::normalize(sum);

    float totalArea = 0.0f;
    for (size_t i = 0; i + 2 < indices.size(); i += 3) {
        glm::vec3 v = areaVector(i);
        float area = glm::length(v);
        totalArea += area;
        if (std::abs(glm::dot(v, mirror.normal)) >= kParallelCosine * area) mirror.area += area;
    }

    glm::vec3 lo(std::numeric_limits<float>::max());
    glm::vec3 hi(std::numeric_limits<float>::lowest());
    mirror.minOffset = std::numeric_limits<float>::max();
    mirror.maxOffset = std::numeric_limits<float>::lowest();
    for (uint32_t index : indices) {
        const glm::vec3& p = vertices[index].position;
        lo = glm::min(lo, p);
        hi = glm::max(hi, p);
        float offset = glm::dot(mirror.normal, p);
        mirror.minOffset = std::min(mirror.minOffset, offset);
        mirror.maxOffset = std::max(mirror.maxOffset, offset);
    }

    mirror.valid = mirror.maxOffset - mirror.minOffset <= kMaxThickness * glm::length(hi - lo) &&
                   mirror.area >= kMinFlatArea * totalArea;
    return mirror;
}

PlanarMirror FindPlanarMirror(const Model& model) {
    PlanarMirror best;
    const auto& meshes = model.GetMeshes();
    for (size_t i = 0; i < meshes.size(); ++i) {
        const auto& mesh = meshes[i];
        if (!mesh || !mesh->IsValid() || !mesh->GetMaterial() || !mesh->GetMaterial()->IsMirror()) {
            continue;
        }
        PlanarMirror candidate = FitPlanarMirror(mesh->GetVertices(), mesh->GetIndices());
        if (candidate.valid && candidate.area > best.area) {
            best = candidate;
            best.meshIndex = i;
        }
    }
    return best;
}

glm::vec4 GetMirrorPlane(const PlanarMirror& mirror, const glm::vec3& eye) {
    const float middle = 0.5f * (mirror.minOffset + mirror.maxOffset);
    if (glm::dot(mirror.normal, eye) >= middle) {
        return glm::vec4(mirror.normal, -mirror.maxOffset);
    }
    return glm::vec4(-mirror.normal, mirror.minOffset);
}

glm::mat4 ReflectionMatrix(const glm::vec4& plane) {
    const glm::vec3 n(plane);
    glm::mat4 m(1.0f);
    for (int col = 0; col < 3; ++col) {
        for (int row = 0; row < 3; ++row) {
            m[col][row] -= 2.0f * n[row] * n[col];
        }
    }
    m[3] = glm::vec4(-2.0f * plane.w * n, 1.0f);
    return m;
}

} // namespace metagfx
