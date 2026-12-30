// ============================================================================
// include/metagfx/scene/PlanarMirror.h
// ============================================================================
#pragma once

#include "metagfx/scene/Mesh.h"
#include <glm/glm.hpp>
#include <cstddef>
#include <vector>

namespace metagfx {

class Model;

/**
 * @brief Flat mesh that can be rendered with a planar reflection pass.
 *
 * A mirror is often a thin panel with a front and a back, so the plane is stored as a
 * normal plus the range of offsets the mesh covers along it. The face nearest the camera
 * is picked per frame.
 */
struct PlanarMirror {
    bool      valid     = false;
    size_t    meshIndex = 0;
    glm::vec3 normal    { 0.0f, 1.0f, 0.0f };
    float     minOffset = 0.0f;  // Smallest dot(normal, position) over the mesh
    float     maxOffset = 0.0f;  // Largest dot(normal, position) over the mesh
    float     area      = 0.0f;  // Surface area facing along +/- normal
};

/// Fit a mirror plane to a mesh. Invalid if the mesh is not flat (curved or too thick).
PlanarMirror FitPlanarMirror(const std::vector<Vertex>& vertices,
                             const std::vector<uint32_t>& indices);

/// Largest flat mesh whose material is a perfect mirror; invalid if there is none.
PlanarMirror FindPlanarMirror(const Model& model);

/// Plane (xyz = unit normal, w = distance) of the face seen from eye, facing toward it.
/// dot(plane, vec4(p, 1)) is positive on the eye's side.
glm::vec4 GetMirrorPlane(const PlanarMirror& mirror, const glm::vec3& eye);

/// World-space reflection across a plane with a unit normal.
glm::mat4 ReflectionMatrix(const glm::vec4& plane);

} // namespace metagfx
