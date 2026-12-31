# Planar Reflections

Flat mirrors are rendered by drawing the scene a second time from a camera reflected across the mirror plane, then sampling that image on the mirror surface. One mirror is active at a time, from one of two sources:

| Source | Where it comes from | Default |
|---|---|---|
| Scene mirror | A flat, perfectly smooth metal mesh in a PBRT scene | On when one is found |
| Floor mirror | A horizontal quad under the model, replacing the ground plane | Off |

A scene mirror takes priority. Both are controlled in the **Mirrors** section of the UI. Reflectivity, height and size apply to the floor mirror only.

## Frame order

1. Shadow pass
2. Reflection pass: model and skybox into an offscreen color + depth target of the swap chain's size
3. Main pass: model, mirror surface, skybox

Resources are created the first time a mirror is active, so other scenes pay nothing. The targets are recreated when the swap chain size changes.

The reflection pass only draws the area that the mirror looks up: `GetReflectionArea()` projects the mirror's vertices and sets the scissor around them. This matters with [ray-traced shadows](ray_tracing.md#ray-traced-shadows), where every pixel drawn costs rays. The pass does not draw depth first, because the depth shader cannot leave out what is behind the mirror.

## Reflection math

For a plane with unit normal `n` and offset `d` (points on it satisfy `dot(n, p) + d = 0`), `ReflectionMatrix()` returns the reflection `p - 2 (dot(n, p) + d) n`. The reflection pass uses `view * reflection` with the main projection, and the reflected camera position for specular terms.

- **Plane side**: `GetMirrorPlane()` picks the face nearest the camera and points the normal toward it.
- **Clipping**: `model.frag` discards fragments with `dot(clipPlane, worldPos) < 0`, so geometry behind the mirror does not appear in it. The main pass uses an all-zero plane, which discards nothing.
- **Lookup**: `mirror.frag` samples at `ndc.xy * 0.5 + 0.5` on every backend. On Metal and WebGPU, where clip-space Y points up, the CPU flips Y in `reflectionMVP`.

The reflection pass has its own camera buffer, push constant buffer and descriptor sets, one per frame in flight. Sharing the main pass buffers would not work, because every draw in a command buffer sees the last value written.

## Finding scene mirrors

`PbrtParser::BuildMaterial()` marks a material as a mirror when it is `mirror`, or a `conductor` whose roughness in the file is 0 (the PBRT default). This is decided before roughness is clamped for shading.

`FindPlanarMirror()` then picks the largest marked mesh that is flat: no thicker than 2% of its bounding box diagonal, with at least 80% of its area parallel to one plane. Thin panels with side faces qualify and curved metal does not; it keeps using the environment map.

## Limitations

- One mirror at a time, and no mirrors within mirrors
- Scene mirrors are off while instancing is enabled, since one plane cannot represent several copies
- The ground plane is not drawn in scene mirror reflections
- Instance culling is off while a mirror is active, because objects outside the view can still be visible in the mirror
- The model is drawn twice, so draw calls roughly double

## Files

- `include/metagfx/scene/PlanarMirror.h`, `src/scene/PlanarMirror.cpp`: detection and plane math
- `src/app/ApplicationMirror.cpp`: resources, reflection pass, mirror surface
- `src/app/mirror.vert`, `src/app/mirror.frag`: mirror surface shaders
