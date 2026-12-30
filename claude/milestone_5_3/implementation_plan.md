# Milestone 5.3: Multi-Light Shadows, Mirrors, Subdivision – Implementation Plan

**Status**: All phases complete

## Context

A first attempt at this milestone was reverted to Milestone 5.2 (`e4d5a2e`) because multi-light shadows were not correct across scenes and APIs. The working tree contains a partial restart:

| Feature | In the working tree | Missing |
|---|---|---|
| Loop subdivision | `LoopSubdivision.h/.cpp`, `PbrtParser::BuildLoopSubdiv()` | Correct parameter name, input validation, a test scene |
| Planar mirror | `mirror.vert/.frag` (compiled), `MirrorBindings`, declarations in `Application.h` | Everything in `Application.cpp` |
| Multi-light shadows | Nothing | Everything |

The tree builds with Vulkan, Metal and WebGPU enabled.

Reading the 5.2 code turned up RHI and shadow problems that mirrors and multi-light shadows would both hit. They are fixed first, in Phase 0. The findings below come from code reading; 0.1 has also been confirmed at runtime.

---

## Phase 0 – Foundations

### 0.1 Shadow map Y orientation on Metal and WebGPU (confirmed)

`calculateShadow()` in [model.frag](../../src/app/model.frag) maps `uv = ndc.xy * 0.5 + 0.5` on every backend. `ShadowMap::UpdateLightMatrix()` also builds the same matrix for every backend, and neither the viewport nor the shader translation flips Y.

- Vulkan: NDC Y points down, so NDC y = +1 is the last texture row (v = 1). The mapping is correct.
- Metal and WebGPU: NDC Y points up, so NDC y = +1 is row 0 (v = 0). The lookup is mirrored vertically.

Confirmed at runtime: Metal and WebGPU match each other and differ from Vulkan. This is an existing 5.2 bug and a likely contributor to the revert.

**Fix**: `ShadowMap::GetDepthPassMatrix()` flips clip-space Y on Metal and WebGPU when rendering the depth pass. The map then has the same contents as on Vulkan, and `uv = ndc.xy * 0.5 + 0.5` is correct everywhere without shader changes. It also makes triangle winding match, so the shadow pipeline's `CullMode::Back` culls the same faces on every backend. The depth pass and the lookup now use separate uniform buffers.

**Convention for this milestone**: offscreen passes keep the shader mapping `uv = ndc.xy * 0.5 + 0.5`, and the CPU supplies matrices that make it correct. The mirror follows the same rule.

### 0.2 Vulkan render passes

| Problem | Location | Fix |
|---|---|---|
| Color attachments always end in `PRESENT_SRC_KHR`, so an offscreen target cannot be sampled correctly | `VulkanCommandBuffer::BeginRendering` | `EndRendering` moves any attachment with `TextureUsage::Sampled` to `SHADER_READ_ONLY_OPTIMAL` with a barrier. This replaces the Vulkan-specific shadow barrier in `Application.cpp` |
| Each `BeginRendering` overwrites `m_CurrentRenderPass` and `m_CurrentFramebuffer`, so extra passes leak | Same | Keep them in a per-command-buffer list and destroy them once the GPU has finished |
| All pipelines are created against a color + depth render pass, but the shadow pass is depth-only, so the two are incompatible | `VulkanDevice::CreateGraphicsPipeline` | Add `PipelineDesc::depthOnly` (default `false`), create a depth-only render pass and use zero color blend attachments |
| Command buffers, with their render passes and framebuffers, are freed right after `Present()`, while the GPU may still be using them | `VulkanDevice::SubmitCommandBuffer` | Keep submitted command buffers until their frame slot is reused |
| Push constant range is 32 bytes, but the app writes through byte 40 | `VulkanPipeline` | Raise the range to 40 |

### 0.3 Rule: one buffer per pass

All draws in a command buffer see the *last* value written to a CPU-visible uniform buffer, because the writes happen during recording or before submission. Reusing one UBO for several lights, or for both the reflected and main cameras, makes every pass use the final value. `m_ShadowUniformBuffer` is also shared between frames in flight.

**Rule for this milestone**: a uniform buffer whose contents differ between passes gets one copy per pass *and* per frame in flight.

**Exit criteria**: existing scenes look the same on Vulkan; the single-light shadow matches on all backends; Vulkan validation layers report no render pass or push constant errors.

---

## Phase 1 – Loop Subdivision

Smallest and most isolated feature, so it lands first.

1. **Parameter name**: PBRT v4 uses `"integer levels"` (default 3). The parser reads `nlevels` (default 2). Read `levels`, falling back to `nlevels` for older files.
2. **Validation**: reject index counts that are not a multiple of 3 and indices outside `P`. Both currently risk out-of-bounds access.
3. **Level cap**: triangle count grows by 4 per level. Clamp to 6 and log a warning.
4. **Normals**: calculate them once after the last level, including at level 0, which kept a placeholder normal before.
5. **Cleanup**: include `<algorithm>` for `std::min`/`std::max`.
6. **Test scenes**: `contemporary-bathroom` already uses `loopsubdiv` for the bathtub and its water, both at `levels` 2 (the same as the current fallback, which hides the parameter bug). Also add `assets/scenes/milestone53-subdiv.pbrt` with a closed cage (cube), an open cage (boundary rules), and the same cage at levels 0, 1 and 3. Add it to the scene list in `Application.cpp`.

**Known limitation**: PBRT also projects vertices onto the limit surface and computes limit normals. We keep area-weighted normals, so silhouettes differ slightly at low levels. Meshes that duplicate vertices along UV seams will crack at the seam.

**Exit criteria**: a closed triangle mesh with F faces yields F × 4ⁿ faces and V - E + F stays constant; no cracks or inverted normals on any backend.

---

## Phase 2 – Planar Mirror

One active mirror plane at any orientation, from one of two sources:

- **Scene mirror**: a flat, perfectly smooth conductor mesh in a PBRT scene. The main test is the wall mirror in `contemporary-bathroom` (`miroir`, a thin vertical panel of about 1.6 x 0.84 units).
- **Floor mirror**: a horizontal quad for single models, off by default and toggled in the UI. When enabled it replaces the ground plane.

A scene mirror takes priority if both are available.

### Frame order

1. Shadow pass
2. **Reflection pass**: model and skybox from the reflected camera, into an offscreen color + depth target
3. Main pass: model, skybox, and the mirror quad sampling the reflection

### Design

- **Reflected camera**: `view * reflect(plane)`, where the plane is a world-space normal and distance, with the main camera's projection, including the Metal Y adjustment made in `Render()`. The specular terms need the reflected camera position.
- **Clipping**: geometry below the mirror must not appear in the reflection. Add `vec4 clipPlane` to the model shader's `PushConstants` UBO and `discard` when `dot(plane, worldPos) < 0`; an all-zero plane disables it. This avoids the per-API depth handling of an oblique near plane.
- **Scene mirror detection**: when a PBRT scene loads, consider meshes whose material is `mirror` or a conductor with roughness 0 in the file. Check this in the parser, because `BuildMaterial` clamps roughness to 0.02. Fit a plane to the largest group of coplanar triangles, so a thin panel with side faces still qualifies, and reject curved meshes. If several qualify, use the largest.
- **Scene mirror drawing**: draw the scene's own mesh with the mirror pipeline, skipping it in the reflection pass and the normal model draw. Orient the plane normal toward the camera each frame.
- **Per-pass data**: the reflection pass gets its own camera UBO, push-constant UBO and descriptor sets for meshes and skybox, each per frame in flight (rule 0.3).
- **Target format**: use `SwapChain::GetFormat()`, not the RGBA8 noted in `Application.h`. Pipelines are created for the swapchain format, so another format would be incompatible with the model pipeline.
- **UV orientation**: keep the shader mapping and have the CPU supply a `reflectionVP` whose Y sign suits the backend (convention in 0.1). Correct the misleading "Y is NOT flipped" comment in `mirror.frag`.
- **Blending**: the Vulkan backend hard-codes blending off, so the current alpha output would have no effect there. Output an opaque `mix(baseColor, reflection, reflectivity)` instead.
- **Culling**: reflection reverses triangle winding. The model pipeline uses `CullMode::None`, so no change is needed; revisit if culling is enabled.
- **Lifetime**: recreate the targets and affected descriptor sets on window resize, and release everything in `ShutdownGPUResources()` so runtime backend switching works.

### Steps

1. Floor mirror first: implement the functions already declared in `Application.h`: `CreateMirrorPipeline`, `CreateMirrorMesh`, `CreateMirrorDescriptorSets`, `CreateReflectionDescriptorSets`, `UpdateMirrorPosition`.
2. Move model and skybox drawing out of `Render()` into helpers that take descriptor sets, so both passes share them.
3. Update and recompile `model.frag`, `mirror.vert` and `mirror.frag`.
4. Add UI controls: enable, reflectivity, size, height.
5. Scene mirrors: detect the plane at load time and draw the scene mesh with the mirror pipeline.

**Out of scope**: several mirrors at once, recursive reflections, and curved or rough metals, which keep using the environment map.

**Exit criteria**: the reflection lines up with the object at its base and stays aligned while the camera moves, on all backends; resizing and backend switching work with the mirror enabled.

---

## Phase 3 – Multi-Light Shadows

### Scope

Up to **4** shadow-casting lights: directional and spot. Point lights stay unshadowed, since they need cube maps or six views each.

### Approach: shadow atlas (recommended)

One 4096×4096 D32 texture split into 2×2 tiles of 2048, the current shadow map resolution.

| Option | RHI changes | Texture bindings | Notes |
|---|---|---|---|
| **Atlas** | None | 1 (unchanged) | One depth pass with a viewport and scissor per tile |
| Texture array | New texture type and per-layer views on 3 backends | 1 | Cleaner sampling, much more backend work |
| Separate maps | None | 4 | Uses 13 of WebGPU's default 16 sampled textures per stage; more shader branching |

An atlas uses 64 MB of depth memory, against 16 MB today.

### Design

- **Shadow data UBO**: `mat4 lightSpace[4]`, `vec4 atlasRect[4]`, bias and count. Written once per frame, one copy per frame in flight. The struct shared by `shadowmap.vert` and `model.frag` is split in two.
- **Depth pass data**: one light-matrix UBO and descriptor set per tile, per frame in flight (rule 0.3).
- **Light-to-tile mapping**: `spotAngles` in `LightData` is full, so send a separate `ivec4 shadowLightIndex` listing the light in each tile. The shader currently shadows only light 0, and only if it is directional.
- **Atlas sampling**: calculate tile-local UVs, treat anything outside [0,1] as lit, and clamp the PCF kernel to the tile so it cannot read a neighbor. Render each tile with the depth pass matrix from 0.1, so tile contents match across backends.
- **WGSL compatibility**: calculate all four factors before any branching, as the current shader does, with loops unrolled.
- **Directional fit**: replace the fixed 30-unit box centered on the origin with an orthographic fit around the scene bounding sphere. The fixed box clips large or off-center scenes and wastes resolution on small ones.
- **Spot lights**: perspective projection with a [0,1] depth range, FOV of twice the outer cone angle, and the far plane at the light range. Reject fragments with `w <= 0`.
- **Culling**: the shadow pipeline culls one side of each triangle, so single-sided or inconsistently wound PBRT meshes can lose their shadows. Compare against `CullMode::None`, which the model pipeline already uses.
- **Bias**: applied in world space before projecting, so one value suits both light types (changed from separate values).
- **Light selection**: the first 4 eligible lights in scene order, so the choice is stable between frames.
- **`m_LightDirection`**: the shadow pass currently overwrites the first directional light's direction with the UI value, including lights loaded from PBRT files. Initialize the UI value from the scene instead.

### Steps (validate each on all backends before the next)

1. Fit the directional frustum to scene bounds, still with one light.
2. Move the single light into atlas tile 0.
3. Add more directional lights.
4. Add spot lights.
5. Add UI: per-light shadow toggle, tile selector for the debug modes. The atlas preview was left out: showing a depth texture in ImGui needs separate work on each backend.

**Exit criteria**: toggling one light's shadow changes only that light's contribution; no light bleeding at tile edges; matching shadows across backends in every test scene.

---

## Test Matrix

Run each entry on Vulkan, Metal and WebGPU, including a runtime backend switch.

| Scene | Lights | Exercises |
|---|---|---|
| `DamagedHelmet.glb`, `bunny.obj` | 3 directional, 1 point (default lights) | Multiple directional shadows, mirror |
| `cornell-box.pbrt` | Distant, point | Unshadowed point light next to a shadowed one |
| `milestone52-test.pbrt` | Distant, spot | Mixed shadow types |
| `classroom/scene-v4.pbrt` | Distant, infinite | Scene-bounds fit |
| `contemporary-bathroom.pbrt` | Area, infinite | No eligible shadow lights, wall mirror, subdivided bathtub |
| `milestone53-subdiv.pbrt` (new) | Distant, spot | Subdivision, combined features |

## Files

| File | Phase |
|---|---|
| `src/rhi/vulkan/VulkanCommandBuffer.cpp`, `VulkanDevice.cpp`, `VulkanPipeline.cpp`, `include/metagfx/rhi/Types.h` | 0 |
| `src/app/model.frag` | 0, 2, 3 |
| `src/scene/ShadowMap.cpp`, `include/metagfx/scene/ShadowMap.h` | 0, 3 |
| `src/scene/pbrt/PbrtParser.cpp`, `src/scene/LoopSubdivision.cpp` | 1 |
| `src/app/mirror.vert`, `mirror.frag`, `BindingLayout.h` | 2 |
| `src/app/shadowmap.vert` | 3 |
| `src/app/Application.h`, `Application.cpp` | 0–3 |

Shader changes need their `.spv` and `.spv.inl` files regenerated.

## Delivery

One commit per phase, each after rendering has been validated by the user, so a problem in Phase 3 can be reverted without losing the rest. The mirror files stay uncommitted until Phase 2.

On completion, update `docs/shadow_mapping.md`, `docs/asset_loading.md`, `docs/vulkan.md` and `CLAUDE.md`, and add `docs/planar_reflections.md`. Also correct the clip-space Y row in `docs/webgpu.md`, which describes WebGPU as Y-down.

## Decisions

1. Shadow atlas rather than a texture array.
2. Four shadow-casting lights, with point light shadows left out.
3. Mirrors at any angle, from PBRT scenes and as a UI-controlled floor.
