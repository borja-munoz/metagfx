# Milestone 6.1: BVH (Bounding Volume Hierarchy) – Implementation Plan

**Status**: Phases 1–4 complete, Phase 5 implemented

## Goal

1. A CPU BVH that answers ray queries against the loaded scene.
2. Backend-neutral interfaces for GPU acceleration structures, ready for Milestone 6.2.

What later milestones need from it:

| Milestone | Uses |
|---|---|
| 6.2 GPU ray tracing | The RHI interfaces. The BVH itself, uploaded for compute shaders on backends without hardware support, and as the reference to test against |
| 6.3 Ray traced shadows | "Is anything in the way" (any-hit) queries |
| 7.1 CPU path tracer | Closest-hit queries with normal, UV and material |

Nothing in the rasterized image changes in this milestone.

## Findings

### Ray tracing support per backend

Checked on the development machine (Apple M3):

| Backend | Hardware ray tracing | Evidence |
|---|---|---|
| Metal | Yes | `supportsRaytracing` and `supportsRaytracingFromRender` are true; Apple9 GPU family. `metal-cpp` already includes the acceleration structure headers |
| Vulkan | **No** | MoltenVK 1.4.0 does not list `VK_KHR_acceleration_structure`, `VK_KHR_ray_query` or `VK_KHR_ray_tracing_pipeline` |
| WebGPU | **No** | The installed Dawn headers have no ray tracing API |

Consequences:

- Support must be a capability the application queries at runtime, not something every backend has.
- Metal uses hardware ray tracing. Vulkan and WebGPU traverse the BVH in **compute shaders**, which runs on any GPU.
- No machine with another ray tracing GPU is available, so the Vulkan ray tracing extensions are left for later.
- The RHI has no compute support yet: no compute pipelines, no dispatch, and WebGPU storage buffers are read-only. Adding it belongs to 6.2.

### The roadmap's "conversion from CPU BVH to hardware AS" is not possible

Vulkan and Metal build their own acceleration structures from triangle buffers, in a private format. They do not accept an existing BVH, so on Metal only the **input** (meshes and instances) is shared. The compute path does use our BVH directly, which is why its layout has to suit the GPU.

### Existing code

- `Mesh` keeps its vertices and indices on the CPU, so building needs no GPU readback.
- PBRT geometry has its transforms baked in, and models are drawn with an identity model matrix. The only instance transforms are those of the N×N grid.
- Largest scenes: the bathroom has about 541,000 triangles in 885 PLY meshes, plus its subdivided bathtub and water. The classroom has about 104,000 in 79.
- `METAGFX_BUILD_TESTS` exists, but `tests/` is empty, so turning it on breaks the build.
- The current `build/` directory is a Debug build, so performance must be measured separately in Release.

---

## Phase 1 – Ray Primitives and Tests

New headers in `include/metagfx/math/`, next to `Frustum.h`:

- **`Ray.h`**: origin, direction, `tMin`, `tMax`. The direction does not have to be normalized, so distances stay comparable after transforming a ray into an instance's space.
- **`AABB.h`**: grow, merge, surface area, center, transform, and the slab test against a ray.
- **`Intersect.h`**: ray-triangle test returning distance and barycentrics.

Design points:

- **Watertight triangle test** (Woop et al. 2013) instead of Möller–Trumbore. Rays through a shared edge always hit one of the two triangles, so ray traced shadows and the path tracer do not get pinhole light leaks.
- **Slab test**: rays parallel to an axis produce infinities and NaN. The comparison order must treat NaN as "no constraint", so a ray lying in a box face still hits.
- **Two-sided**: hits on back faces count, matching `CullMode::None` in the rasterizer. The hit reports which side was struck.

**Tests**: add `tests/CMakeLists.txt` and one executable, `metagfx_tests`, run through CTest. It uses a small assertion macro rather than a new dependency. All randomness is seeded.

**Exit criteria**: tests cover axis-parallel rays, rays starting inside a box, degenerate triangles, shared edges and vertices, and the `tMin`/`tMax` limits.

---

## Phase 2 – BVH over One Mesh

`BVH` in `include/metagfx/scene/BVH.h` and `src/scene/BVH.cpp`:

```cpp
class BVH {
public:
    void Build(const std::vector<Vertex>& vertices, const std::vector<uint32_t>& indices);
    bool Intersect(const Ray& ray, RayHit& hit) const;  // Closest hit
    bool Occluded(const Ray& ray) const;                // Any hit, stops at the first one
};
```

- **Construction**: top-down binned SAH with 16 bins per axis. Leaves hold up to 4 triangles, and a node becomes a leaf when splitting would not reduce the cost.
- **Fallback**: when all centroids coincide, no split plane exists. Split the list in half if there are too many triangles for a leaf.
- **Depth limit**: 32 levels. Close to the limit, nodes are split in half instead of by SAH. Traversal then needs a stack of only 32 entries, on the CPU and in shaders.
- **Node layout**: 32 bytes, stored in one array, with sibling nodes next to each other. Nodes and triangles match std430, so both arrays can be uploaded to storage buffers unchanged.
- **Triangle storage**: a copy of the positions in leaf order, with the original triangle index. Traversal then does not jump around the vertex buffer. For 541,000 triangles this takes about 26 MB (48 bytes each), plus at most 35 MB of nodes.
- **Traversal**: iterative with a fixed-size stack, nearer child first, skipping nodes beyond the closest hit so far.
- **Bad input**: degenerate triangles, non-finite vertices and out-of-range indices are skipped with one warning per mesh.

**Measured** (Release, one thread, Apple M3):

| Scene | Triangles | Build | Depth | Memory | Closest hit |
|---|---|---|---|---|---|
| Classroom | 103,830 | 55 ms | 25 | 8 MB | 3.8 million rays/s |
| Bathroom PLY meshes | 539,228 | 230 ms | 29 | 42 MB | 9.2 million rays/s |

Each scene was built as a single mesh, with rays in random directions from one point. A Debug build is about 20 times slower.

**Exit criteria**: closest-hit distances and occlusion match a brute-force loop over all triangles for random rays, on random triangle soup, a grid, a sphere, and thin and overlapping triangles. Every triangle appears in exactly one leaf, and every node contains its children.

---

## Phase 3 – Scene-Level BVH

`SceneBVH` holds one `BVH` per mesh and a small top-level BVH over instances, the same two levels that GPU APIs use.

```cpp
struct SceneRayHit {
    float t;
    uint32 mesh, triangle, instance;
    glm::vec2 barycentrics;
    bool frontFace;
};
```

- **Instances**: each has a transform and a mesh. A ray is transformed into the instance's space, so the grid reuses one BVH per mesh. Changing the grid rebuilds only the top level.
- **Surface data**: `GetSurface()` interpolates position, normal and UV from a hit. The caller gets the material from the mesh index. It is separate from traversal, because shadow rays do not need it.
- **Building**: on first use, so rasterization pays nothing. The structure copies the positions, so it can outlive the model. The application drops it when a new model loads (Phase 4).
- **Front and back**: decided by the mesh's own winding, as in Vulkan and Metal, so mirroring an instance does not turn it inside out.
- **Level of detail**: always LOD 0, like the shadow pass.
- **Threads**: single-threaded. The bathroom builds well within the target below, so meshes are not built in parallel.
- **Opaque only**: alpha-tested and transparent surfaces block rays. Any-hit filtering belongs to 6.3.

**Measured** (Release, one thread, Apple M3, rays in random directions from one point):

| Scene | Meshes | Build | Closest hit | 10×10 copies: rebuild | 10×10 copies: closest hit |
|---|---|---|---|---|---|
| Classroom | 79 | 28 ms | 2.6 million rays/s | 2 ms | 2.1 million rays/s |
| Bathroom PLY meshes | 880 | 159 ms | 7.6 million rays/s | 39 ms | 3.9 million rays/s |

Two levels are slower than one mesh holding everything (Phase 2), because the boxes of neighboring meshes overlap.

**Exit criteria**: tests with translated, rotated, non-uniformly scaled and mirrored instances match brute force on pre-transformed triangles.

---

## Phase 4 – Checks in the Application

Rendering does not use the BVH yet, so it needs another way to be checked on real scenes.

- **Picking**: a click without dragging casts a ray through the cursor. A window shows the mesh index, triangle, distance, position, normal and material values, and a marker shows the point and its normal.
- **Ray caster**: a button renders the current view's surface normals on the CPU and saves an image, to compare with the existing Normals shadow debug mode.
- **Statistics**: triangles, instances, nodes, depth, memory, build time and rays per second.
- **Normals debug mode**: `model.frag` now normalizes the interpolated normal, so its colors can be compared.

The camera ray comes from the inverse view-projection matrix, which must account for the Y flip on Vulkan and Metal. It is not the same on WebGPU. `Camera::GetRay()` and `Camera::ToScreen()` handle this.

New code goes into `src/app/ApplicationRayQuery.cpp`, following the mirror and shadow files.

**Targets** (Release build, one thread; to be confirmed by measuring): build the bathroom in under 1 second, and trace the classroom's normals at 1280×720 in under 1 second.

**Measured** (Release, Apple M3, 1215×720, 8 threads): the classroom's normals take about 105 ms, so at most 0.84 s of processor time. The full bathroom (601,374 triangles) builds in about 180 ms.

**Compared with the rasterized normals**, outside the UI (583,271 pixels), identical on the three backends:

| Scene | Pixels that differ by more than 2 of 255 |
|---|---|
| Classroom | 85 |
| Bathroom, after orbiting | 88 |

The ground plane, the mirror surfaces and the skybox are not part of the BVH, and the rasterizer may use a lower level of detail. They have to be off when comparing.

**Exit criteria**: the ray-cast normals match the rasterized ones on all three backends, apart from pixels at silhouettes. Picking stays correct after orbiting, resizing, switching models and switching backends.

---

## Phase 5 – RHI Acceleration Structure Interfaces

New header `include/metagfx/rhi/AccelerationStructure.h`:

| Type | Contents |
|---|---|
| `AccelerationStructureGeometry` | Vertex buffer, offset, stride and count; index buffer, offset and count; opaque flag |
| `AccelerationStructureInstance` | Transform, bottom-level structure, 24-bit custom index, 8-bit visibility mask |
| `AccelerationStructureDesc` | Level (bottom or top), geometries or maximum instance count, build flags (fast trace, fast build, allow update) |
| `AccelerationStructure` | Abstract handle, created by the device |

Changes to existing types:

- `DeviceInfo::rayTracing`: `None` by default, `Compute` (BVH traversal in shaders) or `Hardware`.
- `GraphicsDevice::CreateAccelerationStructure()` returns `nullptr` and logs an error unless a backend overrides it.
- `CommandBuffer::BuildAccelerationStructure()` and `UpdateAccelerationStructure()`, with a default that logs an error.
- `BufferUsage::AccelerationStructureInput`, which Vulkan needs on vertex and index buffers.

Scratch memory stays inside the backends, because its size and alignment rules differ. The application fills instances in our own format, and each backend converts them: Vulkan takes a row-major 3×4 matrix, Metal a column-major 4×3 one.

The capability stays `None` on every backend until 6.2 implements the builds.

**Changed from the plan**: `AccelerationStructure` is for hardware only. The BVH belongs to the scene layer, above the RHI, so a compute backend could not build one from GPU buffers. On `Compute` devices the application uploads the arrays of `SceneBVH` to storage buffers, and 6.2 hides the difference above the RHI.

**Checked**: a throwaway Metal implementation of the interface gave the same hits as the CPU BVH in about 115,000 hits, with offsets, masks, mirrored instances and updates. It showed that Metal's default winding option is the right one for our meshes. The Vulkan mapping compiles, but cannot be run here.

**Exit criteria**: all backends compile and behave as before. Each field has been checked against the Vulkan and Metal headers, with the mapping written in `docs/rhi.md`.

---

## Out of Scope

- Compute pipelines, GPU builds and ray tracing shaders (6.2)
- Ray traced shadows (6.3)
- Replacing the sphere-based frustum culling with the BVH
- SIMD or wide (4 or 8 children) BVHs; revisit in 7.1 if the path tracer needs them
- Refitting for animated meshes; the renderer has none

## Risks

| Risk | Mitigation |
|---|---|
| Interfaces designed without an implementation turn out wrong | Keep them small, check each field against both APIs, and expect to adjust them in 6.2 |
| Debug builds trace very slowly | The ray caster runs only on request; measure in Release |
| Long, thin triangles make the tree inefficient (classroom walls) | Report the SAH cost; add spatial splits only if the targets are missed |

## Files

| File | Phase |
|---|---|
| `include/metagfx/math/Ray.h`, `AABB.h`, `Intersect.h` | 1 |
| `tests/CMakeLists.txt`, `tests/*.cpp` | 1–3 |
| `include/metagfx/scene/BVH.h`, `src/scene/BVH.cpp` | 2 |
| `include/metagfx/scene/SceneBVH.h`, `src/scene/SceneBVH.cpp` | 3 |
| `src/app/ApplicationRayQuery.cpp`, `Application.h`, `Application.cpp` | 4 |
| `include/metagfx/rhi/AccelerationStructure.h`, `Types.h`, `GraphicsDevice.h`, `CommandBuffer.h` | 5 |
| `src/scene/CMakeLists.txt`, `src/app/CMakeLists.txt` | 2–4 |

## Delivery

One commit per phase. Phases 1–3 are checked by tests; Phase 4 needs validation by the user.

On completion, add `docs/bvh.md`, update `docs/rhi.md`, `docs/README.md` and `CLAUDE.md`.

## Decisions

1. Metal acceleration structure builds wait for 6.2, as in the roadmap.
2. Click-to-pick is included in Phase 4.
3. Platforms without native support intersect rays in compute shaders. On the available hardware that is every backend except Metal.
