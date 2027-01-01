// ============================================================================
// src/scene/SceneBVH.cpp
// ============================================================================
#include "metagfx/scene/SceneBVH.h"
#include "BVHCommon.h"
#include "metagfx/core/Logger.h"
#include "metagfx/scene/Mesh.h"

#include <algorithm>
#include <cmath>

namespace metagfx {

namespace {

bool IsFinite(const glm::mat4& matrix) {
    for (int column = 0; column < 4; ++column) {
        for (int row = 0; row < 4; ++row) {
            if (!std::isfinite(matrix[column][row])) return false;
        }
    }
    return true;
}

// World-space box, slightly enlarged to cover the rounding of the transform
AABB InstanceBounds(const AABB& box, const glm::mat4& transform) {
    constexpr float MARGIN = 1e-6f;
    const glm::vec3 size = glm::max(glm::abs(box.min), glm::abs(box.max));
    const glm::vec3 margin = MARGIN * (glm::abs(glm::vec3(transform[3])) + glm::abs(glm::vec3(transform[0])) * size.x +
                                       glm::abs(glm::vec3(transform[1])) * size.y +
                                       glm::abs(glm::vec3(transform[2])) * size.z);
    AABB result = box.Transformed(transform);
    result.min -= margin;
    result.max += margin;
    return result;
}

} // namespace

void SceneBVH::Build(const std::vector<MeshView>& meshes, const std::vector<glm::mat4>& transforms) {
    m_Meshes.clear();
    m_Meshes.resize(meshes.size());
    m_BlocksLight.clear();
    uint32 leftOut = 0;
    for (size_t i = 0; i < meshes.size(); ++i) {
        m_BlocksLight.push_back(meshes[i].blocksLight);
        leftOut += m_Meshes[i].Build(meshes[i].vertices, meshes[i].indices);
    }
    if (leftOut > 0) {
        METAGFX_WARN << "SceneBVH: left out " << leftOut
                     << " triangle(s) with no area, invalid positions or invalid indices";
    }
    SetTransforms(transforms);
}

void SceneBVH::SetTransforms(const std::vector<glm::mat4>& transforms) {
    m_Transforms = transforms;
    m_Instances.clear();

    std::vector<BVHInstance> instances;
    std::vector<BVHPrimitive> primitives;
    uint32 leftOut = 0;
    for (uint32 i = 0; i < transforms.size(); ++i) {
        const glm::mat4 worldToObject = glm::inverse(transforms[i]);
        if (!IsFinite(transforms[i]) || !IsFinite(worldToObject)) {
            ++leftOut;
            continue;
        }
        for (uint32 mesh = 0; mesh < m_Meshes.size(); ++mesh) {
            if (m_Meshes[mesh].IsEmpty()) continue;
            const AABB bounds = InstanceBounds(m_Meshes[mesh].GetBounds(), transforms[i]);
            primitives.push_back({ bounds, bounds.Center(), static_cast<uint32>(instances.size()) });
            instances.push_back({ worldToObject, mesh, i });
        }
    }
    if (leftOut > 0) {
        METAGFX_WARN << "SceneBVH: left out " << leftOut << " instance(s) whose transform cannot be inverted";
    }

    // Those that block light first, and apart from the others, so that shadow rays never get near those
    const auto others = std::stable_partition(primitives.begin(), primitives.end(), [&](const BVHPrimitive& primitive) {
        return m_BlocksLight[instances[primitive.index].mesh];
    });
    const uint32 blockers = static_cast<uint32>(others - primitives.begin());
    m_ShadowRoot = blockers == 0 ? NO_NODE : blockers == primitives.size() ? 0 : 1;

    // One instance per leaf: entering a mesh costs far more than testing its box
    m_Nodes = BuildHierarchy(primitives, 1, blockers);
    m_Instances.reserve(primitives.size());
    for (const BVHPrimitive& primitive : primitives) m_Instances.push_back(instances[primitive.index]);
}

template <SceneBVH::Query Type>
bool SceneBVH::Traverse(const Ray& ray, SceneRayHit& hit) const {
    float closest = ray.tMax;
    bool found = false;
    TraverseHierarchy(m_Nodes, RayIntersector(ray), closest, [&](uint32 first, uint32 count) {
        for (uint32 i = first; i < first + count; ++i) {
            const BVHInstance& instance = m_Instances[i];
            const BVH& mesh = m_Meshes[instance.mesh];

            // The direction is not normalized, so distances stay comparable between instances
            Ray local = ray.Transformed(instance.worldToObject);
            local.tMax = closest;
            if constexpr (Type != Query::Closest) {
                found = mesh.Occluded(local);
                if (found) return true;
            } else {
                RayHit candidate;
                if (!mesh.Intersect(local, candidate)) continue;
                found = true;
                closest = candidate.t;
                hit = { candidate.t, instance.mesh, candidate.triangle, instance.instance,
                        candidate.barycentrics, candidate.frontFace };
            }
        }
        return false;
    }, Type == Query::Shadow ? m_ShadowRoot : 0);
    return found;
}

bool SceneBVH::Intersect(const Ray& ray, SceneRayHit& hit) const {
    return Traverse<Query::Closest>(ray, hit);
}

bool SceneBVH::Occluded(const Ray& ray) const {
    SceneRayHit unused;
    return Traverse<Query::Any>(ray, unused);
}

bool SceneBVH::Shadowed(const Ray& ray) const {
    SceneRayHit unused;
    return Traverse<Query::Shadow>(ray, unused);
}

SurfacePoint SceneBVH::GetSurface(const SceneRayHit& hit, const MeshView& mesh) const {
    const uint32* corner = &mesh.indices[3 * static_cast<size_t>(hit.triangle)];
    const Vertex &a = mesh.vertices[corner[0]], &b = mesh.vertices[corner[1]], &c = mesh.vertices[corner[2]];
    const float v = hit.barycentrics.x, w = hit.barycentrics.y, u = 1.0f - v - w;

    const glm::mat4& transform = m_Transforms[hit.instance];
    const glm::mat3 normalMatrix = glm::transpose(glm::inverse(glm::mat3(transform)));

    SurfacePoint surface;
    // More accurate than following the ray, whose rounding error grows with the distance
    surface.position = glm::vec3(transform * glm::vec4(u * a.position + v * b.position + w * c.position, 1.0f));
    surface.geometricNormal = glm::normalize(normalMatrix * glm::cross(b.position - a.position, c.position - a.position));
    surface.texCoord = u * a.texCoord + v * b.texCoord + w * c.texCoord;

    const glm::vec3 normal = normalMatrix * (u * a.normal + v * b.normal + w * c.normal);
    const float length = glm::length(normal);
    surface.normal = length > 0.0f ? normal / length : surface.geometricNormal;
    return surface;
}

BVHStats SceneBVH::GetStats() const {
    BVHStats stats;
    uint32 meshDepth = 0;
    for (const BVH& mesh : m_Meshes) {
        const BVHStats part = mesh.GetStats();
        stats.triangles += part.triangles;
        stats.nodes += part.nodes;
        stats.leaves += part.leaves;
        stats.memory += part.memory;
        meshDepth = std::max(meshDepth, part.depth);
    }
    const HierarchyShape shape = MeasureHierarchy(m_Nodes);
    stats.nodes += static_cast<uint32>(m_Nodes.size());
    stats.leaves += shape.leaves;
    stats.depth = shape.depth + meshDepth;
    stats.memory += m_Nodes.size() * sizeof(BVHNode) + m_Instances.size() * sizeof(BVHInstance);
    return stats;
}

} // namespace metagfx
