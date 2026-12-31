# Shadow Mapping

Up to four directional and spot lights cast shadows at once. Each light's depth is rendered into its own tile of one shared texture, the shadow atlas, which the model shader samples with 3x3 PCF. Point and area lights are not shadowed, since they would need several views each. [Ray-traced shadows](ray_tracing.md#ray-traced-shadows) cover them, and can be compared with shadow maps side by side.

## Frame order

1. **Shadow pass**: one depth-only pass over the 4096x4096 atlas, with a viewport and scissor for each 2048x2048 tile. A light that is the only one casting shadows uses the whole atlas as its tile
2. **Reflection pass**, if a mirror is active (see [Planar Reflections](planar_reflections.md))
3. **Main pass**: `model.frag` calculates one shadow factor per tile and applies it only to the light in that tile

The shadow pass runs even when no light casts shadows, because the model shader always has the atlas bound and it must be in a readable state.

## Choosing lights

`ShadowMap::Update()` gives a tile to the first four eligible lights in scene order, so the choice does not change from frame to frame. A light is eligible if it is directional or spot and `Light::GetCastsShadows()` is true. The UI has a checkbox for each one.

## Fitting

`FitShadowBounds()` runs when a scene loads and returns the sphere the maps should cover.

Meshes that dwarf the rest of the scene are left out of the fit. The classroom scene, for example, stands on a 220-unit ground plane; covering it would leave the room itself with texels of about 15 cm. These meshes still cast shadows inside the fitted area, because the depth range of directional lights covers the whole scene.

| Light | Projection |
|---|---|
| Directional | Orthographic, covering the sphere |
| Spot | Perspective, slightly wider than the outer cone, with near and far planes close to the sphere |

Surfaces outside a tile are lit. Surfaces beyond the far plane are still tested, with their depth clamped to 1.

## Orientation

Shaders always use `uv = ndc.xy * 0.5 + 0.5`. NDC Y points down on Vulkan and up on Metal and WebGPU, so there are two matrices per tile:

- `Tile::lightSpace`, for lookups, is the same on every backend
- `GetDepthPassMatrix()`, for rendering, flips Y on Metal and WebGPU

The tiles then have the same contents everywhere. Projections use GLM's `_ZO` variants, because all three APIs use a [0, 1] depth range.

## Bias

The point being shaded is moved before it is projected:

- toward the light, by `bias`
- along the surface normal, by up to `3 * bias` at grazing angles, where coarse meshes with smooth normals would otherwise shadow themselves

Working in world space gives the same result for orthographic and perspective depth, so one setting suits both light types. The UI value is a fraction of the fitted radius (default 0.002). Lower values reduce light leaking through thin gaps, such as the classroom's ceiling seams, but coarse smooth meshes then start to shadow themselves. The pipeline also applies a slope-scaled depth bias.

The shadow pipeline does not cull faces, so single-sided meshes cast shadows from both sides.

## Atlas sampling

PCF samples are clamped to half a texel inside the tile, so a light never reads its neighbor's depth. Sampling uses `textureLod`, which has no implicit derivatives, so WGSL allows it inside branches and loops.

## Buffers

| Buffer | Copies | Contents |
|---|---|---|
| `m_ShadowUniformBuffer` | One per frame in flight | `ShadowUniforms`: lookup matrices, tile rectangles, light indices, bias |
| `m_ShadowPassUniformBuffer` | One per frame in flight and tile | Depth pass matrix |
| `m_ShadowInstanceBuffer` | One | Every instance transform |

Each tile needs its own matrix buffer because all draws in a command buffer see the last value written. The instance buffer is separate for the same reason: the main pass overwrites its own with only the instances the camera can see, and those outside the view can still cast shadows into it.

## UI and debugging

The **Shadow Mapping** section has the bias, the direction of the first directional light, a checkbox per light, the choice between shadow maps and rays, and debug modes:

| Mode | Shows |
|---|---|
| Shadow Factor | White = lit, black = shadowed, for one tile or the darkest of all |
| Normals | World-space vertex normals, turned towards the camera |
| Tile Coordinates | Tile UV and depth; magenta = outside the tile |

| Problem | Try |
|---|---|
| Speckles or bands on lit surfaces | Raise the bias |
| Shadows detached from their objects | Lower the bias |
| Blocky shadows | Check the `Shadow bounds` log line: a large radius spreads the texels thin |
| A light has no shadow | Check its type and checkbox, and that it is among the first four. For point and area lights, use ray-traced shadows |

## Limitations

- Four lights, with a fixed 2048x2048 tile each, using 64 MB of depth memory
- No cascades, so large scenes have less detail per unit
- The ground plane receives shadows but does not cast them
- The shadow pass always draws full-detail meshes (LOD0)

## Files

- `include/metagfx/scene/ShadowMap.h`, `src/scene/ShadowMap.cpp`: atlas, fitting, light selection
- `src/app/ApplicationShadows.cpp`: buffers, shadow pass, UI
- `src/app/shadowmap.vert`, `src/app/model.frag`: depth pass and sampling
