# Roadmap Review

**Date**: 2026-12-31, after Milestone 6.2. **Status**: accepted, and included in `metagfx_roadmap.md`

## Conclusion

The direction still makes sense: ray-traced shadows, then path tracing, then Direct3D 12. Five things should change:

1. **6.3 without a G-buffer.** The existing forward shader can trace the shadow rays itself.
2. **Automated tests now**, instead of in Phase 11.
3. **A milestone for materials in ray tracing** before path tracing. The roadmap has none, and it is what "real colors" needs.
4. **A small CPU path tracer** as the reference for the GPU version, with light sampling from the start.
5. **Vulkan ray queries**, which can now be tested without buying hardware.

## Proposed order

| Milestone | Contents | Change |
|---|---|---|
| 6.3 | Automated tests, ray-traced shadows for every light, soft shadows | Smaller renderer change, tests added |
| 6.4 | Vulkan ray queries, tested on Lavapipe | New |
| 7.1 | Materials, textures and lights for rays. The ray-traced view shows real colors | New |
| 7.2 | Small CPU path tracer with light sampling, checked against PBRT images | Was 7.1, smaller |
| 7.3 | GPU path tracer with accumulation, checked against the CPU | Same |
| 7.4 | Less noise: better sample patterns, denoising | Merges 7.2 and 10.2 |
| 8.1 | Direct3D 12, tested on WARP | Same place, now testable |
| 8.2 | Direct3D ray tracing with ray queries | Simpler |
| Later | HDR output, editor, volumes, photon mapping, asset system | Same, without the duplicates |

## Reasons

### 6.3: shadows in the forward shader

The roadmap asks for a `HybridRenderer` class, a G-buffer and deferred lighting. None of that is needed for shadows:

- Since 6.2, a shader only has to call `traceAny()`. The lighting code already multiplies each light by a shadow factor.
- Tracing in the fragment shader also covers the ground plane and the mirror image. A G-buffer would need a second one for the mirror.
- `Renderer` and `RasterizationRenderer` are placeholders that nothing uses. All rendering is in `Application`. Moving it out is worthwhile, but separately from a new feature.

The roadmap also says that this mode requires ray tracing hardware. Since 6.2 it does not.

### A small CPU path tracer

Going straight to the GPU was considered, to avoid writing materials and sampling twice. The CPU version stays, for these reasons:

- Comparing the GPU with the CPU BVH exposed errors in 6.2 that were hard to see. A path tracer is harder still: wrong results are often just a little too dark or too bright.
- PBRT's images show that something is wrong, but not where. A path on the CPU can be followed in the debugger.
- It has none of the GPU's limits, such as the number of textures in WebGPU.

It should be correct rather than fast. The material and sampling code could be written once, as GLSL that also compiles as C++ with GLM. This has not been tried.

Light sampling must be there from the start, not in a later milestone. The bathroom is lit by four filaments about 2 cm long, which random rays would almost never hit.

### Materials for rays

Path tracing, ray-traced reflections and a view with real colors all need the same thing: from a hit, the shader has to find the material, its textures and the lights. The difficulty is textures, since WebGPU cannot give a shader an open-ended list of them. The usual answer is to pack them into a few texture arrays, which works on every backend.

### Duplicates and leftovers

- Denoising is in 7.2 and 10.2. HDR output and tone mapping are in 7.1 and 10.3.
- Ray-traced reflections and ambient occlusion are described, but belong to no milestone. Both become optional additions after 7.1.
- 8.2 plans ray tracing pipelines and shader binding tables. Ray queries fit `trace.glsl` better, and SPIRV-Cross can write them in HLSL.
- Photon mapping (9.1) is the least useful item for most scenes. The bathroom is an exception: its bulbs shine through glass, and PBRT renders it with photon mapping.

## Testing other platforms

### Summary

| Where | What it can test | Verdict |
|---|---|---|
| GitHub Actions, Linux + Lavapipe | Vulkan, Vulkan ray queries, validation layers | **Start here** |
| GitHub Actions, Windows + WARP | Direct3D 12 and its ray queries | Yes, with Milestone 8.1. Before that, only that the code builds with MSVC |
| GitHub Actions, Windows + Lavapipe | Vulkan on Windows | Possible, but adds little to the Linux run |
| GitHub Actions, macOS | Metal compute path | Useful. No hardware ray tracing |
| Google Colab with a GPU | Vulkan ray queries on real hardware | By hand, now and then. Not as an automated test |
| Local Linux container + Lavapipe | The same as the Linux run | Quick way to investigate a failure |

The repository is public, so standard runners are free and unlimited. Linux and Windows have 4 cores and 16 GB, macOS 3 cores and 7 GB. Runners with a GPU are paid, and only for organizations.

### Lavapipe

Mesa's Vulkan driver that runs on the CPU. It supports `VK_KHR_acceleration_structure`, `VK_KHR_ray_query` and ray tracing pipelines, so **the Vulkan ray tracing code can be tested without a ray tracing GPU**. On Linux it is one package. On Windows it needs an unofficial build.

The Linux run would also use the Vulkan validation layers, which have been missing in every milestone so far.

### WARP

Microsoft's Direct3D driver that runs on the CPU. The NuGet version supports ray queries (DXR 1.1) since 1.0.8, and claims all of DirectX 12 Ultimate since 1.0.13. Use the NuGet package instead of the one in Windows, to know which version is running.

It makes Direct3D 12 possible without a Windows machine, but not comfortable: every attempt goes through GitHub, and nothing can be tried interactively. Someone should run it on a real Windows machine before it is called finished.

### Google Colab

Right in principle. The free GPU is usually a T4, which has ray tracing cores. The obstacles:

- **No Vulkan driver.** The image has the driver for computing, but not the Vulkan part. One project describes how to add it from NVIDIA's installer. It dates from this month and nobody has confirmed it, but a run in 2023 did show the T4 through Vulkan.
- **Ray queries on it are unconfirmed.** `vulkaninfo` will tell.
- **No window.** That 2023 run lacked `VK_EXT_headless_surface`. Our device needs a window today, so it must learn to work without one.
- **Rules.** The free tier does not guarantee a GPU, and forbids SSH and remote control. A notebook that someone opens and runs is fine; an automated test is not.

### Vulkan ray tracing on this Mac

MoltenVK has an open pull request (#2771) that adds ray queries. It is experimental and has not been merged, but its author and one tester report that it works on M5 machines. If it is merged, the Vulkan path could run on real hardware here. Milestone 6.4 can try it.

### What these tests cannot tell

- **Speed.** Everything runs on the CPU.
- **Driver differences.** NVIDIA, AMD and Intel drivers fail in their own ways.
- **Looks.** Images can be compared with saved ones, but a person has to approve those first.

### What the project needs first

- Paths under `/Users/Borja` in `external/CMakeLists.txt`, `src/rhi/CMakeLists.txt` and `Application.cpp` have to go. The project cannot be built with WebGPU, or find its models, on any other machine.
- A graphics device without a window.
- A way for the application to render a scene to a file, without anyone clicking.
- Large scenes are not in the repository, so tests use the small ones: Cornell box, helmet, antique camera and the test scenes.

## Not verified

- Neither Lavapipe nor WARP has been run with this project. The first phase of 6.3 does so for Lavapipe.
- The project has never been built with MSVC as far as the repository shows. Expect some fixes.
- WebGPU could also be tested on Linux and Windows, since Dawn publishes ready-made builds. It is not known whether they contain the parts of Tint that we use.

## Sources

- Lavapipe: [Mesa feature list](https://gitlab.freedesktop.org/mesa/mesa/-/raw/main/docs/features.txt), [ray tracing pipelines](https://phoronix.com/news/Lavapipe-RT-Pipelines-Mesa-24.1), [Windows builds](https://github.com/pal1000/mesa-dist-win)
- WARP: [NuGet package and release notes](https://www.nuget.org/packages/Microsoft.Direct3D.WARP)
- GitHub: [standard runners](https://docs.github.com/en/actions/reference/runners/github-hosted-runners), [larger runners](https://docs.github.com/en/actions/concepts/runners/larger-runners), [no ray tracing on macOS runners](https://github.com/gogpu/wgpu/pull/531)
- Colab: [FAQ](https://research.google.com/colaboratory/faq.html), [Vulkan on a T4 in 2023](https://forums.developer.nvidia.com/t/vk-ext-headless-surface-is-missing-in-vulkaninfo/276615), [adding the Vulkan driver](https://github.com/kobingogo/omniverse-rtx-on-colab)
- MoltenVK: [pull request #2771](https://github.com/KhronosGroup/MoltenVK/pull/2771)
