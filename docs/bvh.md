# BVH and Ray Queries

A bounding volume hierarchy (BVH) on the CPU answers two questions about the loaded model: what does a ray hit first, and does it hit anything at all. The rasterizer does not use it. It serves picking, and is the basis and the reference for [ray tracing on the GPU](ray_tracing.md).

| File | Contents |
|---|---|
| `include/metagfx/math/Ray.h`, `AABB.h`, `Intersect.h` | Rays, boxes, and the ray-box and ray-triangle tests |
| `include/metagfx/scene/BVH.h` | BVH over the triangles of one mesh |
| `include/metagfx/scene/SceneBVH.h` | One BVH per mesh, and one over their instances |
| `src/scene/BVHCommon.h` | Building and traversal, shared by both levels |
| `src/app/ApplicationRayQuery.cpp` | Picking, normals image and statistics |
| `tests/` | Unit tests |

## Usage

```cpp
SceneBVH bvh;
bvh.Build(meshes, transforms);  // Each transform places a copy of the whole model

SceneRayHit hit;
if (bvh.Intersect(ray, hit)) {
    SurfacePoint surface = bvh.GetSurface(hit, meshes[hit.mesh]);  // Position, normal, UV
}
bool blocked = bvh.Occluded(shadowRay);  // Stops at the first hit
bool shadowed = bvh.Shadowed(shadowRay);  // The same, but passes through meshes without MeshView::blocksLight

bvh.SetTransforms(moved);  // Rebuilds only the instance level
```

- Hits count when `tMin < t < tMax`. Directions do not have to be normalized: `t` is measured in multiples of them.
- The structure copies the positions. `GetSurface()` needs the mesh's vertices and indices again.
- `frontFace` follows the mesh's own winding (counterclockwise is the front), so mirroring an instance does not change it.

## Intersection tests

**Triangles** use the watertight test of Woop et al. (2013): a ray cannot slip between two triangles that share an edge. The edge functions are computed in double precision.

**Boxes** use the slab test, written so that the NaN from a ray lying exactly in a box face does not cause a miss. The far distance is enlarged slightly to cover rounding.

## Building

Nodes are split with the surface area heuristic, using 16 bins per axis. Leaves hold at most 4 triangles, or 1 instance. The depth is limited to 32 per level, which bounds the traversal stack. Triangles that no ray can hit (no area, invalid positions or indices) are left out, with a warning.

Two levels are slower to trace than a single BVH over everything, because the boxes of neighboring meshes overlap. In return, moving or adding copies does not rebuild the meshes. Rays are transformed into each instance's space without normalizing the direction, so `t` stays comparable between instances.

In the instance level, meshes that block light and those that do not are in separate branches below the root. Shadow rays start at the first branch (`GetShadowRoot()`) and never see the other.

Nodes (32 bytes), triangles (48 bytes) and instances (80 bytes) match the std430 layout, so compute shaders can traverse them. Only the indices change on upload, since all meshes share one buffer.

## Performance

Release build, one thread, Apple M3, rays in random directions from one point:

| Scene | Meshes | Build | Closest hits per second | Moving 10×10 copies |
|---|---|---|---|---|
| Classroom | 79 | 28 ms | 2.6 million | 2 ms |
| Bathroom (PLY meshes) | 880 | 159 ms | 7.6 million | 39 ms |

Debug builds are about 30 times slower: the first query in the bathroom takes about 5 seconds.

## In the application

- **Picking**: click the model without dragging. A window shows the mesh, triangle, position, normal and material, and a marker shows the point.
- **Ray Queries > Save Ray-Cast Normals**: traces the current view and saves `raycast_normals.bmp` in the working directory. Compare it with **Shadow Mapping > Debug Mode > Normals**, after turning off LOD, the ground plane, mirrors and the skybox.

The BVH is built on the first query, at full detail (LOD 0), and dropped when a model is loaded.

`Camera::GetRay()` turns a screen position into a ray on every backend. It covers the depth range that the GPU draws, so it cannot hit anything in front of the near plane.

## Tests

```bash
cmake .. -DMETAGFX_BUILD_TESTS=ON
cmake --build . --target metagfx_tests
./bin/metagfx_tests
```

Results are compared with testing every triangle.

## Limitations

- All surfaces block rays: alpha-tested and transparent ones too
- The ground plane and the floor mirror are not included
- Meshes cannot be animated without rebuilding their BVH

See [GPU Ray Tracing](ray_tracing.md) for tracing rays in shaders.
