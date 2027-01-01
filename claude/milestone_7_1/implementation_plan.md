# Milestone 7.1: Materials for Ray Tracing – Implementation Plan

**Status**: Phases 1 and 2 complete. Phase 3 implemented, to be checked by the user

## Goal

A shader can shade whatever a ray hits, with the model's materials, textures and lights, on every backend and both ray tracing paths.

The visible result is a new mode of the ray-traced view, **Colors**, that looks like the normal image. The path tracer (7.3) then uses the same functions for every bounce.

**Exit criterion**: with the same camera, Colors matches the rasterizer with ray-traced shadows in the image test scenes and the helmet. Differences are only expected at edges and in fine texture detail.

## Findings

### What a hit lacks today

A hit gives a mesh, a triangle and barycentrics. The ray-traced view adds normals. Missing are texture coordinates, tangents for normal maps, materials, textures, lights and the environment.

### Textures are the hard part

In the rasterizer, each draw binds the textures of one material. A ray can hit any of them, so all have to be available at once. WebGPU has no open-ended texture lists and guarantees only 16 textures per shader.

| Scene | Images | Sizes |
|---|---|---|
| Helmet, antique camera | 5 and 6 | 2048×2048 |
| Metal rough spheres | 2 | 1024×1024 |
| Bathroom | 8 | 400×400 to 1661×1771 |
| Classroom | 3 | 259×194, 1265×627, 1600×1600 |

| Option | For | Against |
|---|---|---|
| **Pages** (chosen): textures of any size side by side on the layers of a texture array | Exact texels, the GPU filters, two bindings for any number of textures | The shader has to repeat textures itself, and each needs a border |
| One array layer per texture, all resized to the same size | Simplest shader | Blurs or wastes memory, as sizes differ up to 8 times |
| Texels in a storage buffer | No new RHI feature | Filtering and sRGB by hand, slower. The antique camera needs 100 of the 128 MB allowed |
| Texture lists on Vulkan and Metal, something else on WebGPU | The usual way on desktop | Two implementations |

- **Two arrays**: one sRGB (albedo, emissive), one linear (all others), so that the GPU converts colors before it filters, as today.
- **No backend can use 2D texture arrays yet.** `arrayLayers` exists, but Vulkan and Metal still create a plain 2D texture or view, which is invalid with several layers, and WebGPU ignores it.
- **No mip levels**: our textures have none, so rays and the rasterizer read the same texels. The rasterizer also uses anisotropic filtering, so distant textures can differ slightly.
- **The pixels are gone**: they are freed after the upload. The pages need them, and so will the CPU path tracer (7.2).

### One scene instead of two

Shadow rays have their own scene, without glass and lamps. On the compute path each scene takes 4 storage buffers and WebGPU guarantees 8 per shader, so a shader that traces camera and shadow rays would have none left.

Shadow rays can skip those meshes in a shared scene instead:
- **Hardware**: those meshes get a bottom level of their own, and the ray's mask leaves it out.
- **Compute**: those meshes get a branch of their own below the root, and shadow rays start at the other one.

The first attempt skipped the meshes one by one, with `gl_RayFlagsCullNoOpaqueEXT` and a flag per instance. Shadows in the bathroom were 50 to 60% slower on hardware and 16% on the compute path, because the rays still ran into those meshes.

Bathroom, 960×540, 1 ray per light, Metal, mean time per frame over three runs:

| Path | Two scenes (before) | One scene |
|---|---|---|
| Hardware | 19.8 ms | 20.5 ms |
| Compute | 41.4 ms | 43.3 ms |

This also saves memory when shadows and the view are used together.

### Storage buffers on the compute path

| Buffer | Count |
|---|---|
| Scene | 4 |
| Pixels | 1 |
| Triangles: normals, texture coordinates and tangent, with the mesh offsets | 1 |
| Instances: normal matrices | 1 |
| Materials, one per mesh | 1 |
| **Total** | **8 of 8** |

Lights and settings are uniform buffers. The path tracer will need more, for accumulation for example. Materials and instances can then share a buffer, or the device can ask for more than 8 where available.

### Normal maps

`model.frag` derives the tangent from neighboring pixels, which a ray does not have. Each triangle gets its own tangent, from the same formula with its corners. The sign depends on the winding, and mirrored texture coordinates need a test.

Found in Phase 2 and fixed in Phase 3: **that formula pointed the wrong way**, because its result depended on which way the texture lies on the screen. Both shaders now follow the image: red points to where u grows, green to where v gets smaller, as glTF defines it.

Also fixed in Phase 3: textures of PBRT scenes were upside down. PBRT counts v from the bottom of the image.

---

## Phase 1 – One Scene, and Texture Arrays

- **Shared scene**: `traceAny()` gets a variant that skips meshes that do not block light. `m_ShadowScene` and `m_ShadowBVH` go away.
- **RHI**: `TextureType::Texture2DArray` on Vulkan, Metal and WebGPU, with uploads of all layers.
- **Tests**: shadow rays pass through marked meshes on both paths, compared with the CPU. A compute shader reads a texture array.

**Exit criteria**: the approved images do not change. Shadows are as fast as before on the bathroom.

## Phase 2 – Materials on the GPU

- **Images in memory**: `Material` keeps the decoded pixels next to the texture, shared between materials that use the same one.
- **`TexturePages`** (renderer): packs images onto pages, with a border that repeats the opposite edge. The page size follows from the largest image.
- **`RayTracingMaterials`** (renderer): the triangle, instance and material buffers. `RayTracingView` uses it instead of its own normals.
- **`surface.glsl`**: from a `Hit` to position, normal, albedo, roughness, metallic, occlusion and emission.
- **New view modes**: Albedo, Roughness and Metallic.
- **Tests**: packing (no overlaps, borders), on the CPU. Texture reads at edges and across the repeat, compared with a CPU version.

**Exit criteria**: the Albedo mode shows every texture in the right place in all scenes, on all backends.

**Result**: compared with the rasterizer at full detail and without anisotropic filtering, at most 0.07% of the model's pixels differ by more than 8 of 255 (albedo in five scenes, every map of the helmet). With anisotropic filtering it is up to 2%. Comparisons need traced shadows, since the rasterizer draws simplified meshes otherwise.

## Phase 3 – Colors

- **Normal maps first**: fix their direction in `model.frag` and `surface.glsl`.
- **Shared shading**: the lighting of `model.frag` moves to `shading.glsl`, which `trace_view.comp` includes too. The approved images must not change.
- **Colors mode**: direct light from all lights with ray-traced shadows, ambient light or IBL, emission, exposure. The skybox appears where a ray hits nothing.
- **`--view colors`**, so that image tests can show it.
- **Image tests**: Colors is compared with the approved image `cornell_box_traced`, and with a new one of the helmet, which has every kind of texture. Both paths.

**Exit criteria**: the goal above, and the user has checked the view.

**Result**: compared with the rasterizer with traced shadows and without anisotropic filtering, at most 0.07% of the model's pixels differ by more than 8 of 255, in six scenes. The approved Cornell box differs in 0.04%. In the bathroom at 960×540 with 1 ray per light on an Apple M3, Colors takes 15 ms and the rasterizer with traced shadows 21 ms.

**Left open**: with Metal's API validation, the application stops at a pipeline without a depth format. It did so before this milestone.

## Phase 4 – Documentation

`docs/ray_tracing.md`, `docs/material_system.md`, `docs/textures_and_samplers.md`, `docs/rhi.md`, the backend docs, `docs/testing.md`, and performance of the Colors mode.

---

## Out of Scope

- **Ground plane, mirrors and the floor mirror**: they are not part of the model. A PBRT mirror shows its own material in Colors, without reflections
- Alpha-tested surfaces, ray-traced reflections and ambient occlusion: optional afterwards, as in the roadmap
- See-through glass: part of the path tracer
- Mip levels for rays
- Changing materials without creating the buffers again

## Risks

| Risk | Mitigation |
|---|---|
| Moving code out of `model.frag` changes the normal image | Approved images on three backends and Lavapipe |
| Skipping meshes makes shadow rays slower than a scene without them | Measure on the bathroom in Phase 1. If so, shadows keep their own scene in `model.frag`, and only the view shares one |
| Memory: pages duplicate textures on the GPU (up to 100 MB for the antique camera), and pixels stay in memory | Pages are only created when the view is used |
| A page is larger than a device allows | Fall back to smaller images, with a warning |
| Colors and the rasterizer differ where textures shrink in the distance | The image tests use scenes that fill the image |

## Files

| File | Phase |
|---|---|
| `src/renderer/trace*.glsl`, `RayTracingScene.cpp`, `SceneBVH`, `ApplicationRayQuery.cpp`, `ApplicationShadows.cpp` | 1 |
| `include/metagfx/rhi/Types.h`, `src/rhi/*/…Texture.cpp`, `…DescriptorSet.cpp` | 1 |
| `include/metagfx/scene/Material.h`, `Model.cpp`, `PbrtParser.cpp`, `TextureUtils` | 2 |
| `src/renderer/TexturePages.cpp`, `RayTracingMaterials.cpp`, `surface.glsl` (new) | 2 |
| `src/renderer/shading.glsl` (new), `model.frag`, `light_shadow.glsl`, `trace_view.comp`, `RayTracingView.cpp` | 3 |
| `src/app/main.cpp`, `tests/image_tests.sh` | 3 |
| `tests/` | 1, 2, 3 |

## Decisions

1. Textures go on pages, at their original size.
2. Decoded images stay in memory, for the CPU path tracer too.
3. Colors leaves out the ground plane and mirror reflections.
