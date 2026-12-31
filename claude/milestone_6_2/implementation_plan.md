# Milestone 6.2: GPU Ray Tracing – Implementation Plan

**Status**: Phases 1 to 3 complete, Phase 4 implemented, waiting for the user's validation

## Goal

Trace rays on the GPU on every backend, with the same results as the CPU BVH from Milestone 6.1.

| Backend | Path |
|---|---|
| Vulkan, WebGPU | Compute shader that traverses our BVH |
| Metal | Hardware ray tracing. The compute path also works, and is kept to compare |

Normal rendering does not change. The visible result is a debug view with ray-traced normals, updated every frame. Milestone 6.3 then uses the same functions for shadows.

## Findings

### Prototype

Both paths were tried outside the project, on Metal (Apple M3), with 921,600 rays from one point inside each scene. The shaders are GLSL, translated by SPIRV-Cross as in the application.

| Scene and rays | CPU, one thread | Compute | Hardware |
|---|---|---|---|
| Classroom, camera | 2.2 million/s | 146 million/s (6.3 ms) | 214 million/s (4.3 ms) |
| Classroom, random | 1.7 million/s | 38 million/s (24.6 ms) | 152 million/s (6.1 ms) |
| Bathroom, camera | 7.1 million/s | 621 million/s (1.5 ms) | 299 million/s (3.1 ms) |
| Bathroom, random | 8.7 million/s | 194 million/s (4.8 ms) | 215 million/s (4.3 ms) |

- **Results match**: no ray differed in hit or miss, or in front or back side. At most 2 rays per run hit a triangle at a clearly different distance. Up to 707 named another triangle at the same distance, which happens at shared edges and overlapping surfaces.
- **Compute is fast enough** for one ray per pixel. Hardware wins clearly on the classroom, whose long, thin triangles suit our BVH badly.
- **Hardware builds** take 11 ms (classroom) and about 95 ms (bathroom) on the GPU.
- The viewpoints are arbitrary, so the numbers are a guide. Vulkan and WebGPU have not been measured.

### Shaders

- **One GLSL source for hardware too**: SPIRV-Cross translates `GL_EXT_ray_query` to Metal's `intersection_query`. No hand-written Metal code is needed, and the same source would serve the Vulkan extensions later. It needs MSL 2.4; `MetalShader` asks for 2.0.
- **The compute shader translates to WGSL** with Tint. It has not run on WebGPU yet.
- **No double precision**: WGSL and Metal do not have it, so the triangle test uses floats. `precise` keeps the edge test symmetric on Metal and Vulkan. WGSL has no equivalent, and rays did leak between triangles there, so the test now always takes the two points of an edge in the same order.
- **No infinities or NaN**: fast math and WGSL may assume there are none. The box test must not rely on them as the CPU one does, and rays need a finite `tMax`.
- **No `.length()`** on buffer arrays: SPIRV-Cross needs an extra buffer for it. Sizes go in a uniform buffer.

### RHI

| Backend | What is missing or in the way |
|---|---|
| All | No compute pipelines, `Dispatch()`, or way to submit work outside a frame |
| Vulkan | `SubmitCommandBuffer()` waits for a swap chain image. Descriptor sets are bound for graphics only. `BufferMemoryBarrier()` only covers CPU writes read by fragment shaders |
| Metal | `SubmitCommandBuffer()` presents a drawable. Only render encoders receive bindings |
| WebGPU | Storage buffers are always read-only. Bindings and push constants need a render pass. `WaitIdle()` does nothing. `Map()` ignores a failed mapping |

WebGPU guarantees 8 storage buffers per shader stage and the device asks for up to 128 MB each. The compute path needs 4, plus those of each shader, and the bathroom's largest is 26 MB.

---

## Phase 1 – Compute in the RHI

```cpp
struct ComputePipelineDesc {
    Ref<Shader> shader;
    Ref<DescriptorSet> descriptorSetLayout;
    const char* debugName = nullptr;
};
Ref<Pipeline> GraphicsDevice::CreateComputePipeline(const ComputePipelineDesc& desc);

void CommandBuffer::Dispatch(uint32 groupsX, uint32 groupsY = 1, uint32 groupsZ = 1);

// For work outside a frame, such as uploads and checks
void GraphicsDevice::SubmitAndWait(Ref<CommandBuffer> commandBuffer);
```

- **Bindings**: `BindPipeline()` and `BindDescriptorSet()` also work for compute pipelines, outside `BeginRendering()`.
- **Storage buffers**: add `DescriptorType::ReadWriteStorageBuffer`. `StorageBuffer` stays read-only, so nothing that exists changes.
- **Settings** go in uniform buffers, not push constants, which WebGPU does not have.
- **Barriers**: writes from a compute shader must be visible to later dispatches, fragment shaders and copies. `BufferMemoryBarrier()` gets the previous and the next access (`BufferAccess`), whose defaults keep today's behavior. Only Vulkan needs them.
- **Workgroup size**: Metal takes it from the pipeline side, so it is read from the SPIR-V.
- **Reading back**: copy to a `GPUToCPU` buffer, then `Map()`. On WebGPU, `Map()` never returned, because it waited without processing the callback, and it ignored failures. Both are fixed.

**Exit criteria**: a small shader that reads one buffer and writes another gives the right values on the three backends, before and after resizing and switching backend. Existing frames are identical.

**Test**: `metagfx_gpu_tests` (`METAGFX_BUILD_TESTS=ON`) runs `tests/compute_test.comp` on every backend of the build. It needs a GPU and a display, so it is separate from `metagfx_tests`. Missing Vulkan barriers may go unnoticed: MoltenVK can hide them, and the validation layers are not installed.

---

## Phase 2 – Compute Path

New class `RayTracingScene` (`ComputeRayTracingScene` since Phase 3), above the RHI, since it uses both `SceneBVH` and GPU resources:

- **Upload**: one buffer each for the nodes of all meshes, their triangles, the instance-level nodes and the instances. The CPU structures already match std430. Indices are made relative to the whole buffers, so the shader needs no table of meshes. Copied through staging buffers into GPU memory.
- **Shader**: `trace_bvh.glsl` offers `bool traceClosest(Ray, out Hit)` and `bool traceAny(Ray)`. Traversal is one loop with one stack for both levels, as in the prototype.
- **Moving instances** uploads only the instance level, into new buffers.
- **Lifetime**: built on first use and dropped with the model, like the CPU BVH.
- `DeviceInfo::rayTracing` becomes `Compute` on the three backends, Metal included until Phase 3.

**Check**: a "Compare GPU with CPU" button (Ray Queries) traces the current view on both and reports the differences and the times.

**Exit criteria**, on the classroom, bathroom, bunny and an instance grid, on the three backends:

- No differences in hit or miss, except at edges of the geometry
- The same triangle, or another at the same distance (relative error up to 1e-5), for at least 99.99% of the rays
- `traceAny` agrees with `traceClosest`

**Results** (camera rays, 576,000 or 874,800 per run), on the three backends:

| Scene | Hit or miss | Other distance | Another triangle, same distance | Any hit |
|---|---|---|---|---|
| Classroom | 0 | 0 | up to 589 | 0 |
| Classroom, 5 x 5 grid | 0 | up to 2 | up to 81,062 (the copies overlap) | 0 |
| Bathroom | 0 | up to 1 | up to 6 | 0 |
| Bunny, 1 and 49 copies | 0 | 0 | 0 | 0 |

The closest hit took 6 to 14 ms in the classroom and 4 to 8 ms in the bathroom, waiting for the GPU included. The times vary between runs, and show no clear difference between backends.

**Test**: `metagfx_gpu_tests` compares generated scenes, with moved, stretched and mirrored instances, and checks that no ray leaves a closed mesh.

---

## Phase 3 – Hardware Path on Metal

- `MetalAccelerationStructure`, with create, build and update as designed in 6.1. The prototype from that milestone is the starting point.
- **Bindings**: `DescriptorType::AccelerationStructure`. The Metal backend also marks the bottom-level structures as used.
- **Shader**: `trace_hardware.glsl` offers the same functions through `GL_EXT_ray_query`. Shaders include `trace.glsl`, which picks the path, and are compiled twice, once per path.
- **One bottom level for the whole model**, with one geometry per mesh, instead of one per mesh. A hit then gives the mesh and the copy directly, and there are fewer instances to test.
- **Buffers**: mesh vertex and index buffers get `AccelerationStructureInput`.
- `DeviceInfo::rayTracing` becomes `Hardware` where Metal supports it. The UI can switch to the compute path, to compare.

**Exit criteria**: the same comparison as in Phase 2 passes on both paths.

**Results** on the hardware path, 874,800 camera rays:

| Scene | Hit or miss | Other distance | Closest hit | Build | Memory |
|---|---|---|---|---|---|
| Classroom | 0 | 0 | 5 to 6 ms | 19 to 33 ms | 8.6 MB |
| Classroom, 5 x 5 grid | 0 | 0 | 16 ms | | 8.6 MB |
| Bathroom | 0 | 0 | 3 ms | 39 ms | 49.7 MB |
| Bunny, 1 and 49 copies | 0 | 0 | 2 to 3 ms | 8 to 10 ms | 0.4 MB |

**Test**: `metagfx_gpu_tests` runs every scene on both paths, and checks updates of vertices and instances. `UpdateAccelerationStructure()` is not used by the application yet.

**Found on the way**: the comparison accepted old memory as results when a shader had failed to compile. The shader now stamps every result.

---

## Phase 4 – Ray-Traced View

- **Debug view**: a compute shader traces one ray per pixel and writes the color to a storage buffer, which a full-screen triangle draws. Modes: normals, distance, meshes and instances. It replaces the image while it is on, and the UI stays on top.
- **Per frame**: camera and settings are double-buffered, as required by the per-frame buffer rule. So is the output.
- **Statistics**: path in use, build and upload time, GPU memory.
- **Camera rays**: `Camera::GetRay()` gives them at three corners of the screen, and the shader interpolates. The inverse view-projection would lose precision in floats.
- **Normals**: three per triangle, packed into 32 bits each, in one buffer for all meshes. The view uses 7 storage buffers of the 8 that WebGPU guarantees.

**Exit criteria**: ray-traced normals match the rasterized ones on the three backends, as the CPU image did (fewer than 100 of 583,271 pixels). Correct after orbiting, resizing, changing model, switching backend and changing the instance grid. To be validated by the user.

**Results**, ray-traced against rasterized normals at 900 x 640. 285,261 pixels are compared, those outside the UI. The three backends, and the compute path on Metal, give the same counts:

| Scene | Pixels that differ by more than 8 of 255 | Not explained by an edge |
|---|---|---|
| Classroom | 35 | 6 |
| Classroom, after orbiting | 50 | 2 |
| Bathroom | 22 | 2 |
| Bunny | 1 | 0 |
| Helmet, 5 x 5 grid | 17 | 7 |

Changing the model or the backend while the view is on gives fewer than 10. Turning it off restores the usual image exactly.

---

## Out of Scope

- Shadows and other effects in the rendered image (6.3)
- Transparent and alpha-tested surfaces (6.3)
- Vulkan ray tracing extensions: no device to test them on
- Building the BVH on the GPU
- Writable storage textures: storage buffers are enough here. Add them when a shader needs them

## Risks

| Risk | Mitigation |
|---|---|
| Rays slip between triangles on WebGPU, which has no `precise` | The comparison counts missed hits. If any appear, enlarge the triangle test slightly |
| Slow traversal on Vulkan or WebGPU | Measured in Phase 2, before anything depends on it |
| Compute work outside a frame disturbs frame synchronization | `SubmitAndWait()` never touches the swap chain. Existing frames are compared before and after |
| Very large scenes exceed 128 MB per buffer on WebGPU | Report it and leave the feature off. About 2.8 million triangles fit |

## Files

| File | Phase |
|---|---|
| `include/metagfx/rhi/Types.h`, `GraphicsDevice.h`, `CommandBuffer.h` | 1 |
| `src/rhi/{vulkan,metal,webgpu}/*` (pipeline, command buffer, descriptor set, device, shader) | 1, 3 |
| `include/metagfx/renderer/RayTracingScene.h`, `src/renderer/RayTracingScene.cpp` | 2, 3 |
| `src/renderer/trace.glsl`, `trace_bvh.glsl`, `trace_hardware.glsl`, `trace_rays.comp`, `trace_view.*` | 2–4 |
| `include/metagfx/renderer/RayTracingCheck.h`, `src/renderer/RayTracingCheck.cpp` | 2 |
| `include/metagfx/renderer/RayTracingView.h`, `src/renderer/RayTracingView.cpp` | 4 |
| `src/rhi/metal/MetalAccelerationStructure.cpp` | 3 |
| `src/app/ApplicationRayQuery.cpp` | 2, 4 |

## Delivery

One commit per phase. On completion, add `docs/ray_tracing.md` and update `docs/rhi.md`, the backend documents, `docs/README.md`, `CLAUDE.md` and the roadmap.

## Decisions

1. The compute path stays on Metal, switchable in the UI, although hardware is the default.
2. Writable storage textures are left out until something needs them.
3. The milestone ends with the live debug view. Shadows belong to 6.3.
