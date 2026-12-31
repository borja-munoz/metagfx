# Milestone 6.3: Ray-Traced Shadows – Implementation Plan

**Status**: Complete

## Goal

Shadows from every light, traced with rays, in the normal image. Shadow maps stay as the default and as the alternative.

| | Shadow maps (today) | Ray-traced |
|---|---|---|
| Lights with shadows | 4 | All 16 |
| Point and area lights | No shadows | Yes |
| Detail | Limited by the texture | Exact |
| Soft edges | Fixed blur | Depend on the light's size |

The bathroom gains the most. Its five lights are area lights, loaded as point lights, so it has no shadows at all today.

This plan replaces the G-buffer and `HybridRenderer` of the roadmap. See [the roadmap review](../roadmap_review.md) for the reasons.

## Findings

### Where to trace

| Option | For | Against |
|---|---|---|
| **A. In the fragment shader** (proposed) | Small change. Also covers the ground plane and the mirror image | Hidden surfaces trace rays too, unless depth is drawn first. No filtering between pixels |
| B. In a compute shader, into a shadow image | Can be filtered, or traced at half resolution | Needs a depth pass, reading depth in compute shaders, and a second image for the mirror |
| C. G-buffer and deferred lighting | Useful with very many lights | Rewrites the renderer, for at most 16 lights |

Phase 2 measures A before anything is built on it. If it is too slow, B is the way back: `trace.glsl` and the light code stay the same.

### Glass and lamps block their own light

Two of the bathroom's materials would turn it dark:

- The lamps are filaments inside glass globes, and the window light is behind glass. To a shadow ray, glass is as solid as a wall.
- An area light is a point at the center of the glowing mesh, so that mesh can block its own light.

Therefore glass and glowing meshes must not cast ray-traced shadows. A scene can already leave meshes out, on both paths. The parser has to remember which materials are glass, which it forgets today.

### Limits

- **Bindings**: the compute path needs 4 storage buffers in the fragment shader, and WebGPU guarantees 8. The scene's bindings are fixed at 0 to 3, which the model shader already uses, so they must become movable.
- **Cost**: in 6.2, one ray per pixel took 4 to 14 ms in compute shaders and 3 to 6 ms on hardware, for 576,000 to 874,800 pixels. Five lights with 16 rays each would be 80 rays per pixel, too slow to be interactive. Soft shadows need few rays, and a warning in the UI.

---

## Phase 1 – Automated Tests

- **Portable build**: remove the paths under `/Users/Borja`. Dawn is found through `DAWN_DIR`, and models relative to the project.
- **Device without a window**: `CreateGraphicsDevice(api, nullptr)`, without a swap chain. The GPU tests use it.
- **GitHub Actions**, on every push and pull request:

| Job | Runs |
|---|---|
| Linux, Vulkan on Lavapipe | Build, CPU tests, GPU tests with the validation layers |
| macOS, Metal | Build, CPU tests, GPU tests on the compute path |
| Windows, Vulkan | Build and CPU tests |

- Submodules and builds are cached. WebGPU is left out at first.
- Lavapipe is tried in a local Linux container first, since that is quicker than waiting for GitHub.

**Exit criteria**: the three jobs pass. A deliberately broken barrier or binding makes the Linux job fail. The application still finds its models and gives identical frames on this Mac.

**Limit**: if the Windows build needs more than small fixes, it moves to Milestone 8.1.

---

## Phase 2 – One Shadow Ray per Light

- **RHI**: storage buffers and acceleration structures in fragment shaders. On Metal, the render encoder must also mark the bottom level as used.
- **`trace.glsl`**: `TRACE_BINDING` sets the first of the four bindings. The default is 0, so existing shaders do not change.
- **`model.frag`**: compiled three times: as today, and with shadow rays on each path. The normal version stays byte for byte the same.
- **`light_shadow.glsl`**: the direction and distance to each light, shared by both ray versions.
- **Lights**: directional, spot and point. No ray for surfaces that face away or are outside a spot light's cone.
- **Starting point**: moved along the normal, as for shadow maps, to avoid surfaces shadowing themselves. LOD is turned off while rays are used, because rays see the full-detail model.
- **UI**: Shadow Mapping > Method: Shadow Maps or Ray Traced.

**Measure**: frame time with 1 and 5 lights, on both paths, with and without drawing depth first. **Decide here** between A and B.

**Decision: A, drawing depth first.** GPU time per frame at 1215x720 on an Apple M3, waiting included. Single runs of 40 frames, so small differences mean nothing:

| | Shadow maps | Rays, hardware (Metal) | Rays, compute (Metal) | Rays, compute (Vulkan) |
|---|---|---|---|---|
| Classroom, 1 light | 5 ms | 6 ms | not measured | 8 ms |
| Bathroom, 5 lights and a mirror | 5 ms | 24 ms | 46 ms | 50 ms |

- Without depth first, the classroom took 9 ms on hardware and 12 ms in compute.
- The reflection pass took 36 of the bathroom's 56 ms. It now draws only the part of the image that the mirror shows.
- Not in the plan: rays with NaN are rejected. One pixel with a broken normal was enough to hang the GPU.
- Rays end slightly before the light. Rounding decided otherwise whether an area light was blocked by its own mesh.

**Exit criteria**: ray-traced and mapped shadows agree in the classroom, except at the edges. Shadow map frames are identical to before. Three backends match.

---

## Phase 3 – The Right Surfaces Cast Shadows

- **Material flags**: glass, set by the PBRT parser for `dielectric` and by Assimp's opacity. Glowing, from the emissive factor of area lights.
- **A scene for shadows** without glass and glowing meshes. The debug view keeps its own scene with everything, so memory only grows if both are used.
- **UI**: the shadow checkboxes per light also cover point lights.

Glass then casts no shadow at all. Tinted shadows are left out.

**Exit criteria**: the bathroom is lit by its window and lamps, with shadows from the furniture. To be validated by the user.

---

## Phase 4 – Soft Shadows

- **Light size**: a radius for point and spot lights, and an angle for directional ones. The sun's is about 0.27 degrees.
- **Area lights**: rays go to random points of the glowing mesh instead of its center. The position and size of a rectangle or a sphere are enough for the scenes we have.
- **Rays per light**: 1, 4 or 16, with a different pattern in every pixel.
- **No denoiser and no accumulation over frames.** Few rays look grainy. Path tracing needs accumulation in HDR, so it is built there, in 7.3.
- **Both sides are lit** (added after the first check): the walls of the Cornell box have normals that point out of the room, so they were unlit and showed no shadows. `model.frag` now turns normals towards the camera, with shadow maps too.
- **Brightness of area lights** (added after the first check): it was scaled down twice and ignored the light's surface. Now it is the real radiance × surface ÷ distance², from the light's center, with both shadow methods. The film's ISO is still ignored, so the bathroom (ISO 600) needs a higher exposure.

**Exit criteria**: shadows are sharp at the contact point and softer farther away. In the Cornell box, the shape of the shadows matches the reference image in the repository. The room's colored reflected light will be missing. To be validated by the user.

---

## Phase 5 – Comparison and Documentation

- **Split view**: shadow maps on the left, ray-traced on the right, with a line to drag.
- **Debug mode Shadow Factor** also works for ray-traced shadows, for one light or all.
- **Image tests**: the application renders a scene to a file and exits. The Linux job compares the Cornell box with a saved image that the user has approved.
- **Statistics**: rays per frame.

**Exit criteria**: everything correct after resizing, and after changing model, backend and instance grid. Documentation in `docs/ray_tracing.md` and `docs/shadow_mapping.md`.

---

## Out of Scope

- Ray-traced reflections and ambient occlusion
- Colors in the ray-traced view, which need materials (7.1)
- Tinted shadows through glass, and shadows of alpha-tested surfaces. No current PBRT scene uses the latter
- Vulkan ray queries (6.4)

## Risks

| Risk | Mitigation |
|---|---|
| Traversal inside the large model shader is slow | Measured in Phase 2, with option B as the way back |
| Steps in the shadows of coarse, smooth meshes | The same offset along the normal as for shadow maps. Checked on the bunny and the helmet |
| Lavapipe behaves differently from real drivers | The Mac runs remain the reference for images |
| Tests on the CPU are too slow for GitHub | Fewer rays there, set by an environment variable |
| Three versions of the model shader get out of step | One source file. A script compiles all of them |

## Files

| File | Phase |
|---|---|
| `.github/workflows/ci.yml` | 1, 5 |
| `external/CMakeLists.txt`, `src/rhi/CMakeLists.txt`, `src/app/Application.cpp` | 1 |
| `src/rhi/{vulkan,metal,webgpu}/*Device.cpp`, `tests/GPUTest.h` | 1 |
| `src/rhi/metal/MetalDescriptorSet.cpp`, `MetalAccelerationStructure.cpp` | 2 |
| `src/renderer/trace*.glsl`, `src/app/light_shadow.glsl`, `src/app/model.frag` | 2, 4 |
| `src/app/ApplicationScreenshot.cpp`, `src/app/main.cpp`, `tests/CompareImages.cpp`, `tests/image_tests.sh`, `tests/images/` | 5 |
| `src/app/BindingLayout.h`, `src/app/ApplicationShadows.cpp` | 2–5 |
| `include/metagfx/scene/{Material,Light}.h`, `src/scene/pbrt/PbrtParser.cpp`, `src/scene/Model.cpp` | 3, 4 |

## Decisions

1. Shadow rays are traced in the forward shader (option A), without a G-buffer.
2. Automated tests come first.
3. The base color view waits for 7.1, where textures come with it.
