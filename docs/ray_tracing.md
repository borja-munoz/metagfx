# GPU Ray Tracing

Compute shaders can trace rays through the loaded model on every backend. A shader calls the same two functions everywhere, but two paths implement them:

| Path | Backends | How |
|---|---|---|
| Compute | WebGPU, and Vulkan and Metal without ray tracing | The shader traverses the CPU [BVH](bvh.md), uploaded to storage buffers |
| Hardware | Vulkan with ray queries, and Metal from macOS 12, on GPUs that support it | Acceleration structures built by the driver, and ray queries |

`DeviceInfo::rayTracing` tells which one the device offers. The application then uses it by default. The compute path also works where hardware is available, so the two can be compared: in the UI, or with `--ray-tracing compute|hardware` when it starts.

On Vulkan, the application has only used hardware with Lavapipe, a driver that runs on the CPU. The GPU tests also pass on [an NVIDIA T4](testing.md#vulkan-on-a-real-gpu). MoltenVK does not offer ray queries, so Vulkan on a Mac uses the compute path.

The normal image can use it for [shadows](#ray-traced-shadows). There is also a debug view.

| File | Contents |
|---|---|
| `include/metagfx/renderer/RayTracingScene.h` | The model on the GPU, one class per path |
| `src/renderer/trace.glsl` | The functions for shaders. Includes `trace_bvh.glsl` or `trace_hardware.glsl` |
| `include/metagfx/renderer/RayTracingView.h`, `src/renderer/trace_view.*` | The debug view |
| `include/metagfx/renderer/RayTracingCheck.h`, `src/renderer/trace_rays.comp` | Comparison with the CPU |
| `src/app/light_shadow.glsl`, `model.frag` | Ray-traced shadows |
| `src/app/ApplicationRayQuery.cpp` | Creation, updates and UI |
| `src/app/ApplicationShadows.cpp` | Choice between shadow maps and rays, and its UI |
| `tests/RayTracingTests.cpp`, `ComputeTests.cpp` | GPU tests |

## Tracing rays in a shader

```glsl
#version 460
#extension GL_GOOGLE_include_directive : require
#include "trace.glsl"

Ray shadowRay;
shadowRay.origin = origin;
shadowRay.tMin = 0.001;
shadowRay.direction = direction;
shadowRay.tMax = 100.0;  // Must be finite

Hit hit;
if (traceClosest(shadowRay, hit)) { /* hit.t, mesh, triangle, instance, barycentrics, frontFace */ }
bool blocked = traceAny(shadowRay);  // Stops at the first hit
bool shadowed = traceShadow(shadowRay);  // The same, but passes through glass and area lights
```

- Bindings 0 to 3 belong to the scene. The shader's own start at 4. Define `TRACE_BINDING` before the include to start somewhere else, as `light_shadow.glsl` does.
- Rays with values that are not finite hit nothing. Without this check, one such ray would visit the whole BVH and could hang the GPU.
- Hits count when `tMin < t < tMax`. The direction does not have to be normalized: `t` is measured in multiples of it.
- `barycentrics` are the weights of the triangle's second and third vertex.
- `instance` is the index into the transforms that the scene was made from.
- `hit` is only valid if `traceClosest()` returns true.

Compile every such shader twice, once per path, and convert both results with `src/app/convert_spv.py`:

```bash
glslangValidator -V name.comp -o name.comp.spv
glslangValidator -V --target-env vulkan1.2 -DTRACE_HARDWARE name.comp -o name_hardware.comp.spv
```

Changing `trace.glsl` or the files it includes means compiling every shader that uses it again.

## Using it from C++

```cpp
// Compute path
auto scene = ComputeRayTracingScene::Create(device, sceneBVH);
// Hardware path, from the buffers that the meshes already have
auto scene = HardwareRayTracingScene::Create(device, meshBuffers, transforms);

DescriptorSetDesc desc;
desc.bindings = scene->GetBindings();  // Then add the shader's own, from 4
```

- Pick the shader version with `scene->GetPath()`.
- Creating a scene and moving its instances wait for the GPU, so neither can be done while recording a frame.
- `SetInstances()` (compute) and `SetTransforms()` (hardware) move the copies without touching the meshes. Call `GetBindings()` again afterwards.
- `Create()` returns null if there is nothing to trace or the device cannot do it.

See [RHI](rhi.md#compute) for compute pipelines, dispatches and barriers.

## Compute path

The arrays of all meshes are joined into one buffer of nodes and one of triangles. Indices are made relative to the whole buffers, so the shader needs no table of meshes. Two more buffers hold the nodes over the instances, and the instances.

Traversal is one loop with one stack for both levels. The stack has 64 entries, which is enough because the CPU limits each level to a depth of 32.

**Watertightness**: rays must not slip between triangles that share an edge. The CPU uses double precision for this, which shaders do not have. Instead, `traceEdge()` always computes an edge from the same end, so both triangles get exactly opposite results. This works even if the compiler fuses operations, which WGSL offers no way to prevent.

**Limits**: a buffer cannot exceed `DeviceInfo::maxStorageBufferSize`, which is at least 128 MB. That is enough for about 2.8 million triangles. WebGPU guarantees 8 storage buffers per shader stage, of which the scene uses 4.

## Hardware path

The bottom level holds the whole model, with one geometry per mesh, and the top level holds the copies. A hit then gives the mesh and the copy directly. Meshes that are not drawn keep their place with a triangle that no ray can hit.

Meshes that do not block light get a bottom level of their own, and each copy places both. Their instances have different masks, so shadow rays skip the second one entirely.

SPIRV-Cross translates `GL_EXT_ray_query` to Metal. Do not name a variable `ray` in a function that uses ray queries: it clashes with the Metal type of that name.

The [RHI document](rhi.md#ray-tracing) describes acceleration structures.

## Ray-traced shadows

**Shadow Mapping > Method** replaces the [shadow maps](shadow_mapping.md) with rays from every pixel to every light. All 16 lights can cast shadows, point and area lights included. Shadow maps stay the default.

### How they work

`model.frag` traces the rays while it lights each pixel. It is compiled three times: with shadow maps, and with rays on each path. `src/app/compile_model_shader.sh` creates all of them.

- **Depth first**: the model's depth is drawn before its colors, so hidden surfaces trace no rays. This uses a pipeline with `PipelineDesc::colorWriteEnable` off. Both passes must calculate exactly the same depth, so `model.vert` declares `gl_Position` as `invariant`, which Metal needs MSL 2.1 for. The mirror image leaves this out, and is cut to the area of the mirror instead.
- **Settings**: `tracedLights` in the shader's settings has one bit per light. Lights without theirs keep using shadow maps. `splitX` is where the rays start in the side by side view.
- **Start and end**: rays start with the same offset as shadow map lookups, controlled by **Shadow Bias**, and end that far before the light.
- **Saved rays**: surfaces that face away from the light, or are outside a spot light's cone, trace none.
- **Full detail**: the model is always drawn at LOD 0. A simplified surface would be shadowed by the detailed one that the rays hit.

### What casts shadows

Glass does not: PBRT `dielectric` materials, and imported ones that let light through or have an opacity below 1 (in glTF, only if the material asks for blending). `Material::BlocksLight()` decides. Neither do the meshes of PBRT area lights, since the light is inside them. These meshes are in the same scene as the others, but in a separate branch: an instance mask leaves them out on hardware, and on the compute path shadow rays start at the node above the others. Skipping them one by one during traversal made hardware shadows 50 to 60% slower in the bathroom, where the rays kept running into their boxes.

### Soft edges

Every light has a size, and rays go to random points of it:

| Light | Size |
|---|---|
| Directional | An angle, 0.27 degrees for the sun |
| Point, spot | A radius |
| Area | The rectangle around its mesh, or a sphere if the mesh is not flat |

PBRT distant, point and spot lights have no size, so their shadows are hard until one is set in the UI. **Edges** selects 1, 4 or 16 rays per light, or hard edges for all of them. Each pixel shifts the same even pattern (R2) by its own random amount (PCG2D), which stays the same from frame to frame. There is no filter, so few rays look grainy.

### Comparing both methods

- **Side by Side** shows shadow maps on the left of a line and rays on the right. The line can be dragged.
- **Debug Mode > Shadow Factor** works with both, for one light or the darkest of all.

### Performance

Apple M3, 1215x720 pixels, time per frame on the GPU with Metal's hardware path:

| Scene | Lights | Shadow maps | Hard | Soft, 4 rays |
|---|---|---|---|---|
| Bathroom | 5 area lights | 8 ms | 25 ms | 101 ms |

The Cornell box, with one area light, takes 13 ms with 16 rays, and 16 ms on the compute path of Vulkan. The UI shows the most rays that a frame can need. WebGPU has not been measured.

## In the application

Everything is under **Ray Queries**:

- **Ray-Traced View** replaces the image with one ray per pixel, traced again every frame. The UI stays on top.
- **Show** selects what it displays:

| Mode | Shows |
|---|---|
| Normals | World space normals, with the colors of **Shadow Mapping > Debug Mode > Normals** |
| Distance | Brighter is closer. Medium gray is the distance to the point that the camera orbits |
| Meshes | One color per mesh |
| Instances | One color per copy of the model |

- **Hardware Ray Tracing** (only where available) switches between the paths. The image should not visibly change.
- **Compare GPU with CPU** traces the current view on both, and shows the differences and the times.
- GPU memory and build time are shown below.

The GPU scene is created on first use, at full detail (LOD 0), and dropped with the model.

### How the view works

`trace_view.comp` writes one color per pixel to a storage buffer, and a full-screen triangle draws it. `Camera::GetRay()` gives the rays at three corners of the screen and the shader interpolates, which is more precise than inverting the view-projection matrix in floats. Settings and pixels exist once per frame in flight.

The shader needs the vertex normals, which are not part of the scene. The view uploads three per triangle, packed into 32 bits each. It uses 7 of the 8 storage buffers that WebGPU guarantees.

## Accuracy

Camera rays compared with the CPU, 576,000 or 874,800 per run. The compute column covers the three backends:

| Scene | Compute: hit or miss differs | Compute: other distance | Hardware: any difference in either |
|---|---|---|---|
| Classroom | 0 | 0 | 0 |
| Classroom, 5×5 grid | 0 | up to 2 | 0 |
| Bathroom | 0 | up to 1 | 0 |
| Bunny, 1 and 49 copies | 0 | 0 | 0 |

Rays that pass an edge, or hit overlapping surfaces, may report another triangle at the same distance. This is expected.

The view's normals match the rasterized ones, except for at most 50 of the 285,261 pixels compared. Most of those are at the edges of triangles.

## Performance

Closest hit for 874,800 camera rays on an Apple M3, including the wait for the GPU:

| Scene | Compute | Hardware | Hardware build | Hardware memory |
|---|---|---|---|---|
| Classroom | 6 to 14 ms | 5 to 6 ms | 19 to 33 ms | 8.6 MB |
| Bathroom | 4 to 8 ms | 3 ms | 39 ms | 49.7 MB |

The compute times are for 576,000 or 874,800 rays. They vary between runs, and show no clear difference between backends. The frame rate of the view has not been measured.

## Tests

```bash
cmake .. -DMETAGFX_BUILD_TESTS=ON
cmake --build . --target metagfx_gpu_tests
./bin/metagfx_gpu_tests
```

They run on every backend of the build and on both paths. They need a GPU, or a software driver such as Lavapipe, but no display. See [testing.md](testing.md) for the automated runs. They compare generated scenes with the CPU, including moved, stretched and mirrored copies, and check that no ray leaves a closed mesh. On hardware, they also build and trace in one command buffer, and update structures in place. The debug view has no automated test. [Image tests](testing.md#image-tests) cover the shadows, on both paths if asked to.

## Limitations

- **No materials**: the view cannot show the colors of the scene. A shader knows which mesh and triangle a ray hit, but materials, textures and lights are not available to it.
- All surfaces block rays, alpha-tested and transparent ones too. Shadow rays leave out glass
- Shadows of glass are not tinted, there are none
- The ground plane, the floor mirror and the skybox are not included
- The speed of Vulkan's hardware path is unknown: it has not been measured on a real GPU
- Meshes cannot be animated without creating the scene again

---

**See Also**:
- [Ray Tracing Hardware](ray_tracing_hardware.md) - What GPUs and APIs offer, and what is planned here
- [Shadow Mapping](shadow_mapping.md) - The other shadow method
- [BVH and Ray Queries](bvh.md) - The CPU side, and how the BVH is built
- [RHI](rhi.md) - Compute and acceleration structures
