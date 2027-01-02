# Milestone 7.3: GPU Path Tracer – Implementation Plan

**Status**: Approved

## Goal

Move through a scene and see it path traced: noisy at first, and sharper for as long as the camera is still. The same code renders stills with any number of samples.

**Exit criterion**: on every backend and both ray tracing paths, the image converges to the one from the CPU path tracer (7.2). The user has checked the view.

## Findings

### The shared code works on every backend

`src/renderer/path/` was written as GLSL that also compiles as C++, but no shader has used it until now. A trial shader with a placeholder material traced 20,000 small triangles inside a sphere: 1280×720, 1 sample per pixel, up to 8 bounces, Apple M3.

| Backend | Path | Time per sample | Pixels that differ from Metal compute |
|---|---|---|---|
| Metal | Compute | 157 ms | – |
| Vulkan (MoltenVK) | Compute | 154 ms | 0 of 921,600 |
| WebGPU | Compute | 215 ms | 0 |
| Metal | Hardware | 32 ms | 9 |

- Translation to MSL and WGSL needs no changes.
- Hardware is about 5 times faster here. Real scenes, with textures and more kinds of materials, will give other times: Phase 2 measures them.
- The CPU and the GPU use the same random numbers for each pixel and sample. So single samples can be compared, without waiting for the noise to go away.

### What the shader still lacks

| Needed by `path.glsl` | Today |
|---|---|
| Mirror, glass, index of refraction, thin | Only on the CPU |
| Geometric normal, side that glows, probability of each light | Only on the CPU |
| Triangles that glow, with their textures | `PathTracer::Scene::FindLights()`, on the CPU |
| Sky, with its table for choosing bright parts | `SkyLight`, on the CPU |
| Point, spot and directional lights | On the GPU already |

### Storage buffers

WebGPU guarantees 8 per shader, and the view already uses all of them. The path tracer would need 10.

| Buffer | Now | 7.3 |
|---|---|---|
| Scene (compute path) | 4 | 4 |
| Triangles | 1 | 1 |
| Instances, materials and glowing triangles | 2 | 1, joined |
| Sky | – | 1 |
| Pixels | 1 | 1, the HDR sum |
| **Total** | **8** | **8 of 8** |

Joining them is better than asking for more than 8: this Mac offers exactly 10 through WebGPU, but other devices may not. Nothing is left for 7.4 and 7.5. They can move the sky to a texture, or use more passes.

Buffers can be as small as 128 MB. That is enough for the HDR sum of a 4K image (16 bytes per pixel) and a sky of 2048×2048.

### Long frames

One sample can take longer than a frame, mainly on the compute path. Windows resets the driver if the GPU is busy for about 2 seconds, and the UI would stutter long before. So a sample can be split into bands of rows, spread over several frames.

---

## Phase 1 – The Scene on the GPU

- **Shared preparation**: finding the glowing triangles moves out of `PathTracer.cpp`, so that the CPU and the GPU use the same list.
- **`RayTracingMaterials`**: one buffer for instances, materials and glowing triangles. Materials get the missing values.
- **`surface.glsl`**: returns everything that `path.glsl` needs. The Colors view must not change or get slower.
- **Sky**: uploaded from `SkyLight`, with fewer pixels if it does not fit.
- **Tests**: `SurfaceTests.cpp` compares the new values with the CPU, for glass, mirrors, both sides and mirrored copies. New tests read lights and sky back.

**Exit criteria**: the GPU and the CPU agree on every value. The approved images do not change.

**Result**: lights and sky are identical on the GPU, and the materials agree, on every backend and path. The approved images are unchanged, and so is every bit of the CPU path tracer's Cornell box. Colors in the bathroom at 1280×720, 1 ray per light, mean of three runs on Metal: 14.1 ms before and 13.6 ms after on hardware, 23.9 and 23.7 ms on the compute path. That is no difference beyond the variation between runs. Glowing triangles are only uploaded for the path tracer (`RayTracingMaterials::AddLights()`), since a model with a glow texture and many copies can have hundreds of thousands of them.

## Phase 2 – The Path Tracing Shader

- **`path_trace.comp`**, compiled for both paths: adds one sample per pixel to the HDR sum, and leaves out those that are not finite, as the CPU does.
- **`GPUPathTracer`** (renderer): buffers, pipeline, bands of rows, and reading the result back. It works at any size, without a window.
- **Tests**: the CPU and the GPU trace the same small scenes, with one sample and with many. They cover diffuse, metal, glass, mirrors, lights and sky, on every backend and path.
- **Measure** the Cornell box, classroom and bathroom: time per sample, and against the CPU.

**Exit criteria**: nearly all pixels match the CPU with one sample, and the averages match within the noise with many. Paths that pass very close to an edge may differ.

**Result**: in the test scenes, at most 2 of 2,700 single paths differ from the CPU, on every backend and path, and averages by less than 0.02%. In the three real scenes, averages are within 0.4% (WebGPU in the bathroom) and mostly within 0.1%.

- The first comparison of the Cornell box and the classroom was only right on average. `fromNormalSpace()` switched formula at z = 0, where every upright wall is, so rounding decided which path was followed. It now switches at z = −0.6.

Time per sample on an Apple M3. The CPU is a Release build with 8 cores:

| Scene | Size | CPU | Metal hardware | Metal compute | Vulkan compute | WebGPU compute |
|---|---|---|---|---|---|---|
| Cornell box | 512×512 | 56 ms | 11 ms | 10 ms | 10 ms | 13 ms |
| Classroom | 1280×720 | 1077 ms | 117 ms | 255 ms | 256 ms | 374 ms |
| Bathroom | 1280×720 | 893 ms | 111 ms | 218 ms | 225 ms | 327 ms |

So large scenes need the coarser image while the camera moves (decision 2) on hardware too. None comes close to the 2 seconds after which Windows resets the driver, but slower GPUs could.

## Phase 3 – The Interactive View

- **New mode, Path Traced**, in the ray-traced view, and `--view path`.
- **Accumulation**: restarts when the camera, size, model, lights, materials, copies or ray tracing path change. Exposure does not restart it.
- **Tone mapping pass**: a full-screen triangle reads the HDR sum and applies exposure and gamma. The other modes keep their own colors.
- **While moving**: lower resolution if a sample takes too long (decision 2).
- **UI**: samples so far, time per sample, maximum bounces, exact glass, an optional sample limit, and a restart button.

**Exit criteria**: smooth to move in, and no traces of the previous view. Checked on Metal, Vulkan and WebGPU, and by the user.

**Result**: the time between frames decides how many pixels a frame traces. After moving the camera for two seconds and back, the image is identical to one that never moved, on every backend. Switching views, copies, ray tracing path, backend, model, window size and lights while path tracing works without errors. Bathroom at 1280×720 on an Apple M3 with a 120 Hz screen:

| | Metal hardware | Metal compute | Vulkan compute | WebGPU compute |
|---|---|---|---|---|
| One sample while still | 107 ms | 213 ms | 227 ms | 320 ms |
| Time per frame while moving | 12 ms | 14 ms | 14 ms | 21 ms |
| Width and height while moving | 1/3 | 1/4 | 1/4 | 1/4 |

The Cornell box keeps its full size while moving, at 21 ms per frame.

- Models without a PBRT sky were lit by the default lights only, in front of a black background. Phase 4 changes this.
- The coarse image bothered the user a bit, so Phase 4 allows longer frames while moving: 1/2 of the width and height on Metal hardware (27 ms), 1/3 on Metal compute (25 ms), 1/4 on WebGPU (22 ms).

## Phase 4 – Stills

- **Command line**: `--path-trace <samples>` uses the GPU, at any `--size` (decision 1).
- **UI**: a button saves the current image as PNG or PFM.
- **Image tests**: the Cornell box is compared with the Tungsten reference on every backend and path, as the CPU version is today.
- **Full check**: classroom and bathroom, GPU against CPU.

**Exit criteria**: stills match the CPU version in all three scenes.

**Result**: averages are within 0.1% of the CPU in all three scenes, except for 0.4% in the bathroom on WebGPU at 8 samples, which is a single very bright pixel (0.01% without it). The Cornell box still matches with 1024 samples, so the sum stays precise. In the classroom, 1 to 2% of the paths separate from those of the CPU, as many in each sample, without changing the average.

- **Environment as sky**: models without lights and a sky of their own are lit by the application's environment instead of the default lights, on the GPU and the CPU. A checkbox in the view turns this off.
- **Environment maps fixed**: `tools/ibl_precompute` stored every face upside down, so the sky had visible edges, in the normal views too. The three maps were made again.
- **Found, not fixed**: the irradiance and prefiltered maps have bright dots. The sun fills 59 pixels of the sky but gives 64% of its light, and the tool's 1024 random directions only hit it by chance.

## Phase 5 – Documentation

`docs/path_tracing.md`, `docs/ray_tracing.md`, `docs/testing.md`, `README.md`, `CLAUDE.md` and the roadmap, with measured times. New run of the Colab notebook, for Vulkan hardware ray tracing.

---

## Decisions

All approved.

| | Question | Decision |
|---|---|---|
| 1 | Does `--path-trace` use the GPU or the CPU? | The GPU, and `--cpu` for the reference. It falls back to the CPU, with a message, if the GPU cannot do it |
| 2 | What happens if a sample takes too long while the camera moves? | The image gets coarser, and full resolution returns when it stops. The alternative is always full resolution, with a slow response on the compute path |
| 3 | Is the tone curve part of this? | No: clamp and gamma stay, so that all views can be compared. Film-like curves are Milestone 7.6 |

## Out of Scope

- Better sample patterns and denoising: 7.4
- Reuse of earlier frames while the camera moves: 7.5
- Ground plane and floor mirror, which are not part of the model. Mirrors in the scene do work
- Animated objects, and depth of field

## Risks

| Risk | Mitigation |
|---|---|
| One more value per material slows down the Colors view | Measured before and after in Phase 1 |
| The full shader is too large or slow to compile somewhere | The trial took under 0.5 s to compile. Measured again in Phase 2, on all backends |
| The GPU is busy for too long and the driver resets | Bands of rows, sized from the measured time |
| Lavapipe is too slow for the new tests on GitHub | Small images and few samples |
| A change that should restart the accumulation is missed | One function compares everything that the image depends on. Restart button |
| The sum loses precision after very many samples | Compared with the CPU at a high count in Phase 4 |

## Files

| File | Phase |
|---|---|
| `src/renderer/PathTracer.cpp`, `RayTracingMaterials.cpp`, `surface.glsl`, `tests/SurfaceTests.cpp` | 1 |
| `src/renderer/path_trace.comp`, `GPUPathTracer.cpp`, `tests/GPUPathTracerTests.cpp` (new) | 2 |
| `RayTracingView.cpp`, `ApplicationRayQuery.cpp`, `main.cpp`, tone mapping shader (new) | 3 |
| `ApplicationScreenshot.cpp`, `tests/image_tests.sh` | 4 |
