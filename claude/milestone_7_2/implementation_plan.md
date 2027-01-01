# Milestone 7.2: CPU Path Tracer – Implementation Plan

**Status**: Phases 1 to 5 complete. Phase 6 in progress

## Goal

Correct global illumination on the CPU: light that bounces between surfaces, soft shadows, reflections and glass. It is the reference for the GPU path tracer (7.3), so being correct matters more than being fast.

It runs from the command line and saves an image. The interactive version is 7.3.

**Exit criterion**: the Cornell box matches its reference image, and the classroom comes close to its own, with every remaining difference explained.

## Findings

### References

The scene folders have HDR renders made with Tungsten, another path tracer. They replace the PBRT images that the roadmap mentions: there are none here, and PBRT is not installed.

| Scene | Reference | Use |
|---|---|---|
| Cornell box | 1024×1024, in the repository | **Numbers**. Only matte surfaces and one area light, so nothing is approximated |
| Classroom | 1280×720, not in the repository | **Numbers**, with larger tolerances. Coated surfaces, metal, sun and sky |
| Bathroom | 1024×1024, not in the repository | **By eye only**. Our file is another version of the scene, with other lights |

They are EXR files with a complicated compression (PIZ). macOS can read them, so no library is needed: I convert the Cornell box once to averages of 8×8 pixels, as a PFM of about 200 KB in `tests/images`. Averages also hide noise and differences at edges.

### The rasterizer's material is not good enough

`shading.glsl` was tested with a white surface in even white light, where nothing should get lost:

| Roughness | White metal, seen from the front | Seen at a flat angle (73°) |
|---|---|---|
| 0.04 | 0% of the light is reflected | 0% |
| 0.1 | 4% | 2% |
| 0.2 | 48% | 24% |
| 0.3 | 98% | 46% |
| 0.5 | 86% | 46% |
| 1.0 | 31% | 47% |

- **Smooth metal turns black**: `DistributionGGX()` limits its denominator to 0.0001, which cuts off the highlight below a roughness of about 0.27. The rasterizer shows this too: highlights of lights on smooth surfaces are too dark.
- **Flat angles lose half**: the shadowing term is a common approximation for games, not the one that belongs to GGX.

The path tracer gets the exact formulas. The first problem is also a bug in the rasterizer, so it is fixed there.

### PBRT materials are read inaccurately

| Problem | Effect |
|---|---|
| PBRT's roughness is used as ours, but the scales differ: ours is squared, and PBRT takes the square root of its own unless `remaproughness` is false | The bathroom's 0.0104 should be 0.32 here, but becomes 0.04, far too shiny. The classroom's 0.1 should be 0.32 too |
| `coateddiffuse` ignores `uroughness` and `vroughness` | The classroom's coated surfaces get 0.5 instead of 0.22 to 0.32, or 0.03 |
| `diffuse` still reflects 4%, as plastic does | The walls of the Cornell box cannot match |
| `eta` and `k` given as RGB are ignored | Metals of the classroom are a neutral 0.9 |

Fixing these changes the normal image as well.

### Lights

- **Area lights** are meshes. The path tracer samples their triangles and ignores the list of 16 lights that the rasterizer uses for them, or they would count twice.
- **The sky's pixels** are dropped after the upload. They have to stay, as the textures do since 7.1.
- **Point and spot lights** are scaled by 0.001 and fade in a way that is not physical. The path tracer uses them as they are, so both renderers agree. They will not match PBRT, and no reference has them.

### Camera

For PBRT scenes, the application turns the camera to the center of the model, and ignores where the file looks. That makes orbiting easy, but a comparison with a reference needs the same view.

### One source for CPU and GPU

Tested with a small file: the same GLSL compiles with `glslangValidator` and, with GLM, as C++. Three rules are needed:

- Numbers end in `f` (`0.5f`), which GLSL accepts
- No swizzles such as `.xyz`
- `OUT(vec3)` and `INOUT(uint)` macros instead of `out` and `inout`

So the materials, the sampling and the path itself can be written once. Each side only provides `traceClosest()`, `traceShadow()`, `getSurface()` and access to the lights.

The price: a mistake in shared code is in both, so comparing GPU and CPU will not show it. The references and the mathematical tests below are there to catch those.

### Speed

The CPU BVH traces 2.6 (classroom) to 7.6 (bathroom) million rays per second on one thread of an Apple M3. That is enough for tests in seconds, and for a clean image in minutes. No SIMD and no other optimizations.

---

## Phase 1 – Groundwork

Everything that changes the existing image comes first, separately, so that it can be checked on its own.

- **Metal API validation**: fix the pipeline without a depth format, left open in 7.1, so that Metal can be tested with validation from here on
- **PBRT materials**: the four problems above. `Material` gets a flag for surfaces without a coating
- **Highlights**: no more cut-off in `DistributionGGX()`
- **Camera**: PBRT scenes start with the view of the file. The center for orbiting moves onto the line of sight

**Exit criteria**: the user has checked the bathroom and the classroom, and approved images that changed. Metal validation is clean.

**Result**:

- **Metal validation**: the pipeline was ImGui's, which was not told about the depth buffer.
- **Found on the way**: the parser moved the camera for a `Scale` before `LookAt`, where PBRT only mirrors the picture. The old view towards the model's center had hidden it. The bathroom and the classroom now open with the view of their references.
- **Materials without a type** are matte with 50% reflectance, as in PBRT.
- **Highlights**: the helmet and the metal spheres hardly change, because lights are points to the rasterizer and highlights on smooth surfaces are tiny.
- The two approved subdivision images were made again. The Cornell box and the helmet stay within the tolerance of theirs.

## Phase 2 – Matte Surfaces and Area Lights

- **`src/renderer/path/`**: `sampling.glsl` (random numbers, directions), `bsdf.glsl` (materials), `path.glsl` (the loop), shared as described above
- **`PathTracer`** (renderer): works on tiles with all cores. Needs no GPU. The result does not depend on the number of threads
- **Paths**: a ray towards a light at every hit, and one that continues. Russian roulette ends paths that carry little light, without changing the average. At most 64 bounces
- **Area lights**: triangles chosen by brightness and size
- **Command line**: `--path-trace <samples>`, with `--screenshot` for a PNG, or a PFM for the HDR values
- **Comparison**: `metagfx_compare_images` also compares a PFM with a reference, by averages of blocks

**Tests** (CPU, also on GitHub):
- Inside a closed box whose walls glow and reflect evenly, the brightness is known exactly: emission / (1 − albedo)
- Sampled directions follow the probabilities that they claim
- One and several threads give the same image

**Exit criteria**: the average of the Cornell box is within 1% of the reference, and 95% of the blocks within 3%.

**Result**: with 256 samples at 1024×1024, the average is within 0.04% and 95% of the blocks within 2.3%, in 49 s on an Apple M3. What remains is noise: it halves with four times the samples. The image test uses 64 samples at 512×512, which take 3 s, with a wider limit for the blocks.

Area lights of PBRT scenes shine only on their front side in the path tracer. The other views still show the glow on both.

## Phase 3 – All Materials

- **Microfacets**: exact GGX with visible normal sampling, for metals and coatings. A random choice between coating and matte base
- **Multiple importance sampling** (MIS): combines rays towards lights with rays that follow the material. Without it, either smooth surfaces or small lights are very noisy
- **Textures and normal maps**: `getSurface()` in C++, from `SceneBVH::GetSurface()` and the images in memory. It gives the same values as `surface.glsl`, which already has a CPU version in the GPU tests
- **glTF models**: glowing surfaces with a texture count as lights

**Tests**: no material reflects more than it receives, exchanging both directions gives the same result, and light sampling, material sampling and MIS give the same average.

**Exit criteria**: the tests pass, and the helmet and the metal spheres look right to the user.

**Result**: all tests pass, and the Cornell box still matches its reference. The CPU materials (`HitSurface`) go through the same checks as `surface.glsl`. Rough metal loses light, because light that bounces more than once between microfacets is left out: a fully rough white metal reflects 31% from the front (the exact value without those bounces is 1 − ln 2). Point, spot and directional lights come in Phase 4, so the models were checked with temporary lamps.

## Phase 4 – Sky, Sun and the Classroom

- **Sky**: keeps its pixels, and is sampled by brightness, so that bright parts are found quickly
- **Directional, point and spot lights**, with their size

**Exit criteria**: the average of the classroom is within 5% of the reference, and larger differences in single places are explained. PBRT's coated materials are more complex than ours, so an exact match is not expected.

**Result**: sky, directional, point and spot lights work, and their tests pass. The classroom needed three findings:

- **Coated colors**: PBRT gives the color under the coating, where part of the light is reflected back down and absorbed again. The wood was 40 to 90% too bright. The parser now converts colors and textures of `coateddiffuse`, which changes the normal image too.
- **The `.pbrt` file is not the scene of the reference**: the original Tungsten scene has a sun with a radius of 5°, and metals darkened to 75% (chairs) and 47% (window frames). The conversion lost both, so the file as it is gives a brighter image with sharp sunlight.
- With the sun and the metals of the original, the reference is 0.98 × our sun + 1.00 × our sky, and half of the image differs by less than 1.5%. Checked with a temporary copy of the scene and the application.

PBRT scenes without lights kept those of the scene before. They now get the default ones, which the path tracer leaves out if there is a sky.

## Phase 5 – Glass and the Bathroom

- **Glass**: reflects and refracts, smooth or rough, with the `eta` of the file
- **Light through glass**: a ray towards a light cannot bend, so a lamp inside a glass globe is only found by chance, which is very noisy. This is the bathroom's case, and why its file asks for photon mapping. By default, such rays pass straight through glass and lose what it reflects, close to what shadows do today. `--exact-glass` turns this off, for comparisons

**Exit criteria**: the user has checked the bathroom.

**Result**: `dielectric`, `thindielectric` and glTF's transmission work, and perfect mirrors are exact. Glass bends light on the way to the camera, also in mirrors. After other surfaces it only dims the light, unless `--exact-glass` is given. In the bathroom, both give the same average brightness (0.6604 and 0.6605), and the default has far fewer bright dots.

- glTF glass without a volume, and materials that only blend, are thin sheets that do not bend light
- Rough glass is only lit by what paths find by chance, so directional, point and spot lights leave no highlight on it
- The file asks for `iso 600`, which makes PBRT's image 6 times brighter. The application ignores it. That factor makes the window, the tub and much of the walls too bright

## Phase 6 – Documentation

`docs/path_tracing.md` (new), `docs/testing.md`, `docs/pbr_rendering.md`, `docs/asset_loading.md`, and the image tests on GitHub.

---

## Out of Scope

- Interactive display, and accumulation while the camera is still: 7.3
- Better sample patterns and denoising: 7.4
- Caustics through glass: 9.1 and 9.2
- Light lost between microfacets on rough metal. PBRT loses it too
- Physical point and spot lights
- Alpha-tested surfaces, bump maps and `measured` materials

## Risks

| Risk | Response |
|---|---|
| Phase 1 changes the look of scenes that were already approved | One commit per change, with images before and after |
| Slightly too dark or too bright, without an obvious cause | The Cornell box first, where nothing is approximated, and tests with known results |
| A mistake in shared code is in both path tracers | References and mathematical tests, not only CPU against GPU |
| The classroom differs for reasons that are not ours | The reference was made from another file format. Compare single materials and lights before changing code |
| Windows compiles the shared code differently | GitHub builds it from Phase 2 |

## Decisions

All three were approved by the user.

1. **Phase 1 changes the normal image.** Correct roughness makes the bathroom less shiny, and highlights on smooth surfaces get brighter. The alternative is to leave the rasterizer alone, and both renderers would differ.
2. **Command line only**, without a button in the UI, since 7.3 brings the interactive version.
3. **Light passes straight through glass** by default. It is not exact, but the exact version would leave the bathroom too noisy to use.
