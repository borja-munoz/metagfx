// ============================================================================
// src/scene/LoopSubdivision.cpp
// ============================================================================
#include "metagfx/scene/LoopSubdivision.h"

#include <glm/glm.hpp>
#include <algorithm>
#include <map>
#include <vector>
#include <cstdint>

namespace metagfx {

// ─────────────────────────────────────────────────────────────────────────────
// Internal helpers
// ─────────────────────────────────────────────────────────────────────────────

// Canonical edge key: always (min, max) so each undirected edge maps to one entry.
struct EdgeKey {
    uint32_t a, b;  // a < b always
    EdgeKey(uint32_t u, uint32_t v) : a(std::min(u,v)), b(std::max(u,v)) {}
    bool operator<(const EdgeKey& o) const {
        return a != o.a ? a < o.a : b < o.b;
    }
};

struct EdgeInfo {
    int   face[2]  = {-1, -1};  // up to two adjacent face indices
    int   faceCount = 0;
    uint32_t midVertex = UINT32_MAX; // index of the new midpoint vertex (odd vertex)

    // For each adjacent face, store the index of the vertex opposite this edge.
    // Face 0: vertices are (a, b, opposite0), Face 1: vertices are (a, b, opposite1).
    uint32_t opposite[2] = {UINT32_MAX, UINT32_MAX};

    void AddFace(int faceIdx, uint32_t oppositeVertex) {
        if (faceCount < 2) {
            face[faceCount] = faceIdx;
            opposite[faceCount] = oppositeVertex;
            ++faceCount;
        }
    }
    bool IsBoundary() const { return faceCount == 1; }
};

// ─────────────────────────────────────────────────────────────────────────────
// Main Subdivide function
// ─────────────────────────────────────────────────────────────────────────────

void LoopSubdivision::Subdivide(std::vector<Vertex>& vertices,
                                 std::vector<uint32_t>& indices) {
    const uint32_t origVertCount  = static_cast<uint32_t>(vertices.size());
    const uint32_t origFaceCount  = static_cast<uint32_t>(indices.size() / 3);

    // ── Step 1: Build edge adjacency ─────────────────────────────────────────
    std::map<EdgeKey, EdgeInfo> edgeMap;

    for (uint32_t f = 0; f < origFaceCount; ++f) {
        uint32_t v0 = indices[f * 3 + 0];
        uint32_t v1 = indices[f * 3 + 1];
        uint32_t v2 = indices[f * 3 + 2];

        edgeMap[EdgeKey(v0, v1)].AddFace(f, v2);
        edgeMap[EdgeKey(v1, v2)].AddFace(f, v0);
        edgeMap[EdgeKey(v2, v0)].AddFace(f, v1);
    }

    // ── Step 2: Build vertex neighbour lists for even-vertex update ──────────
    // For each vertex: neighbour vertex indices and whether the vertex is on a boundary.
    std::vector<std::vector<uint32_t>> neighbours(origVertCount);
    std::vector<bool>                  isBoundaryVert(origVertCount, false);

    // For boundary vertices: the two boundary neighbours
    std::vector<uint32_t> boundaryNeighbour0(origVertCount, UINT32_MAX);
    std::vector<uint32_t> boundaryNeighbour1(origVertCount, UINT32_MAX);

    for (auto& [key, info] : edgeMap) {
        uint32_t a = key.a, b = key.b;
        // Bidirectional neighbours
        neighbours[a].push_back(b);
        neighbours[b].push_back(a);

        if (info.IsBoundary()) {
            isBoundaryVert[a] = true;
            isBoundaryVert[b] = true;
            // Record boundary neighbour
            if (boundaryNeighbour0[a] == UINT32_MAX) boundaryNeighbour0[a] = b;
            else                                      boundaryNeighbour1[a] = b;
            if (boundaryNeighbour0[b] == UINT32_MAX) boundaryNeighbour0[b] = a;
            else                                      boundaryNeighbour1[b] = a;
        }
    }

    // ── Step 3: Create odd (midpoint) vertices ───────────────────────────────
    // Reserve space: original + one new vertex per edge
    uint32_t newVertStart = origVertCount;
    vertices.resize(origVertCount + edgeMap.size());

    uint32_t edgeIdx = 0;
    for (auto& [key, info] : edgeMap) {
        uint32_t a = key.a, b = key.b;
        const Vertex& vA = vertices[a];
        const Vertex& vB = vertices[b];
        Vertex mid{};

        if (info.IsBoundary()) {
            // Boundary edge: simple midpoint
            mid.position = 0.5f * (vA.position + vB.position);
            mid.texCoord = 0.5f * (vA.texCoord + vB.texCoord);
        } else {
            // Interior edge: 3/8*(A+B) + 1/8*(C+D)
            const Vertex& vC = vertices[info.opposite[0]];
            const Vertex& vD = vertices[info.opposite[1]];
            mid.position = 0.375f * (vA.position + vB.position)
                         + 0.125f * (vC.position + vD.position);
            mid.texCoord = 0.375f * (vA.texCoord + vB.texCoord)
                         + 0.125f * (vC.texCoord + vD.texCoord);
        }
        mid.normal = glm::vec3(0.0f);  // recomputed later

        info.midVertex = newVertStart + edgeIdx;
        vertices[info.midVertex] = mid;
        ++edgeIdx;
    }

    // ── Step 4: Update even (original) vertex positions ──────────────────────
    // Work on a copy of original positions to avoid reading updated values.
    std::vector<glm::vec3> origPos(origVertCount);
    std::vector<glm::vec2> origUV(origVertCount);
    for (uint32_t i = 0; i < origVertCount; ++i) {
        origPos[i] = vertices[i].position;
        origUV[i]  = vertices[i].texCoord;
    }

    for (uint32_t i = 0; i < origVertCount; ++i) {
        if (isBoundaryVert[i]) {
            // Boundary vertex: 3/4*V + 1/8*(N0 + N1)
            uint32_t n0 = boundaryNeighbour0[i];
            uint32_t n1 = boundaryNeighbour1[i];
            if (n0 != UINT32_MAX && n1 != UINT32_MAX) {
                vertices[i].position = 0.75f * origPos[i]
                                     + 0.125f * (origPos[n0] + origPos[n1]);
                vertices[i].texCoord = 0.75f * origUV[i]
                                     + 0.125f * (origUV[n0] + origUV[n1]);
            }
            // else: isolated boundary vertex (corner with <2 boundary edges) — leave unchanged
        } else {
            // Interior vertex: (1 - n*β)*V + β * Σneighbours
            uint32_t n = static_cast<uint32_t>(neighbours[i].size());
            float beta = (n > 3) ? (3.0f / (8.0f * n)) : (3.0f / 16.0f);
            glm::vec3 sumPos(0.0f);
            glm::vec2 sumUV(0.0f);
            for (uint32_t nb : neighbours[i]) {
                sumPos += origPos[nb];
                sumUV  += origUV[nb];
            }
            vertices[i].position = (1.0f - n * beta) * origPos[i] + beta * sumPos;
            vertices[i].texCoord = (1.0f - n * beta) * origUV[i]  + beta * sumUV;
        }
    }

    // ── Step 5: Build new index buffer (4 triangles per original triangle) ───
    std::vector<uint32_t> newIndices;
    newIndices.reserve(origFaceCount * 4 * 3);

    for (uint32_t f = 0; f < origFaceCount; ++f) {
        uint32_t v0 = indices[f * 3 + 0];
        uint32_t v1 = indices[f * 3 + 1];
        uint32_t v2 = indices[f * 3 + 2];

        uint32_t e01 = edgeMap.at(EdgeKey(v0, v1)).midVertex;
        uint32_t e12 = edgeMap.at(EdgeKey(v1, v2)).midVertex;
        uint32_t e20 = edgeMap.at(EdgeKey(v2, v0)).midVertex;

        // 4 sub-triangles
        newIndices.insert(newIndices.end(), {v0,  e01, e20});
        newIndices.insert(newIndices.end(), {v1,  e12, e01});
        newIndices.insert(newIndices.end(), {v2,  e20, e12});
        newIndices.insert(newIndices.end(), {e01, e12, e20});
    }

    indices = std::move(newIndices);
}

void LoopSubdivision::ComputeNormals(std::vector<Vertex>& vertices,
                                     const std::vector<uint32_t>& indices) {
    // Accumulate face normals into each vertex, then normalize.
    const uint32_t totalVerts = static_cast<uint32_t>(vertices.size());
    std::vector<glm::vec3> normals(totalVerts, glm::vec3(0.0f));
    const uint32_t newFaceCount = static_cast<uint32_t>(indices.size() / 3);

    for (uint32_t f = 0; f < newFaceCount; ++f) {
        uint32_t i0 = indices[f * 3 + 0];
        uint32_t i1 = indices[f * 3 + 1];
        uint32_t i2 = indices[f * 3 + 2];
        glm::vec3 edge1 = vertices[i1].position - vertices[i0].position;
        glm::vec3 edge2 = vertices[i2].position - vertices[i0].position;
        glm::vec3 fn    = glm::cross(edge1, edge2);  // weighted by area (no normalize)
        normals[i0] += fn;
        normals[i1] += fn;
        normals[i2] += fn;
    }

    for (uint32_t i = 0; i < totalVerts; ++i) {
        float len = glm::length(normals[i]);
        vertices[i].normal = (len > 1e-8f) ? normals[i] / len : glm::vec3(0.0f, 1.0f, 0.0f);
    }
}

void LoopSubdivision::SubdivideN(std::vector<Vertex>& vertices,
                                  std::vector<uint32_t>& indices,
                                  int levels) {
    for (int i = 0; i < levels; ++i) {
        Subdivide(vertices, indices);
    }
    ComputeNormals(vertices, indices);
}

} // namespace metagfx
