// ============================================================================
// include/metagfx/scene/LoopSubdivision.h
// ============================================================================
#pragma once

#include "metagfx/scene/Mesh.h"
#include <vector>
#include <cstdint>

namespace metagfx {

/**
 * @brief CPU-side Loop subdivision for triangular meshes.
 *
 * Implements the Loop subdivision scheme for triangle meshes as used in
 * PBRT v4 Shape "loopsubdiv". Handles both interior and boundary vertices/edges.
 *
 * Reference: C. Loop, "Smooth Subdivision Surfaces Based on Triangles" (1987).
 */
class LoopSubdivision {
public:
    /**
     * Apply one level of Loop subdivision in-place.
     * Each triangle is split into 4; vertex positions are updated with Loop weights.
     * UVs are smoothed with the same weights. Normals are left stale: call
     * ComputeNormals() after the last level.
     */
    static void Subdivide(std::vector<Vertex>& vertices,
                          std::vector<uint32_t>& indices);

    /**
     * Apply @p levels levels of Loop subdivision in-place.
     * Normals are recomputed even if levels <= 0, since control cages carry none.
     * Indices must be valid and form complete triangles.
     */
    static void SubdivideN(std::vector<Vertex>& vertices,
                           std::vector<uint32_t>& indices,
                           int levels);

    /** Recompute smooth, area-weighted vertex normals from the triangles. */
    static void ComputeNormals(std::vector<Vertex>& vertices,
                               const std::vector<uint32_t>& indices);
};

} // namespace metagfx
