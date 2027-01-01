# CPU Path Tracer

The path tracer calculates how light travels through a scene: soft shadows, light that bounces between surfaces, reflections and glass. It runs on the CPU and is the reference for the GPU version planned in Milestone 7.3, so being correct matters more than being fast. The other views only calculate light that comes straight from the lamps, and estimate the rest.

```bash
./metagfx --scene scene.pbrt --size 1280x720 --path-trace 256 --screenshot image.png
```

| Option | Meaning |
|---|---|
| `--path-trace <samples>` | Paths per pixel. Four times as many halve the noise |
| `--screenshot <file>` | `.png` for the colors on the screen, `.pfm` for linear HDR colors |
| `--exact-glass` | Glass also bends the light of lamps, see [Glass](#glass) |

There is no button in the UI. Use a Release build, since a Debug build is about 28 times slower. The application still needs a backend and a window to load the scene, but the image does not depend on the backend.

| File | Contents |
|---|---|
| `include/metagfx/renderer/PathTracer.h`, `src/renderer/PathTracer.cpp` | The renderer: tiles, threads, and the scene for the shared code |
| `src/renderer/path/sampling.glsl` | Random numbers and directions |
| `src/renderer/path/bsdf.glsl` | How surfaces, mirrors and glass reflect light |
| `src/renderer/path/lights.glsl`, `sky_mapping.glsl` | The sky, and directional, point and spot lights |
| `src/renderer/path/path.glsl` | The loop that follows a path |
| `include/metagfx/renderer/HitSurface.h` | Material at a hit, with textures: the CPU version of `surface.glsl` |
| `include/metagfx/renderer/SkyLight.h` | The sky's pixels, prepared for sampling |
| `src/app/ApplicationScreenshot.cpp` | Lights, camera and saving the image |
| `tests/PathBSDFTests.cpp`, `PathTracerTests.cpp` | Tests |

## How it works

Paths start at the camera and go backwards, towards the light. `tracePath()` does this at every hit:

1. Add the surface's own glow.
2. Choose a random point of a glowing triangle, a random direction of the sky, and one of the other lights. Add what arrives from each, if nothing is in between.
3. Choose a random direction that the material reflects well, and continue there.

The average of many paths is the result. From the fourth hit on, paths that carry little light end at random, and the rest count more to make up for it (Russian roulette). This does not change the average. The limit is 64 bounces.

**Finding light in two ways.** Step 2 is good for small lights, and step 3 for smooth surfaces. Both can find the same light, so each result is weighted by how likely each way was to find it (multiple importance sampling). `PathTracerSettings::strategy` turns one of them off, because tests check that the average stays the same.

**Threads.** The image is divided into tiles of 16×16 pixels, which all cores work on. The random numbers depend only on the pixel and the sample, so the result is the same with any number of threads.

## Code for CPU and GPU

The files in `src/renderer/path/` are GLSL, but also compile as C++ with GLM. `PathTracer.cpp` includes them inside a struct, where their functions can reach the scene. The GPU version will include the same files, so both calculate the same.

The rules are at the top of `sampling.glsl`:

- Numbers end in `f`.
- No swizzles such as `v.xyz`.
- `OUT(type)` and `INOUT(type)` instead of `out` and `inout`.
- Never call a function that uses random numbers twice in one expression. C++ does not say which call comes first.

The comments at the top of `path.glsl` and `lights.glsl` list what the includer provides, such as `traceClosest()` and `getSurface()`. No shader uses these files yet, so the build only checks the C++ side.

## Materials

| Part | Model |
|---|---|
| Metal, coating | Microfacets: GGX, with height-correlated Smith shadowing. Directions are chosen among the microfacets that the viewer sees |
| Matte base | What the coating lets through on the way in and out, so that a smooth white surface reflects everything |
| Coating | Exact Fresnel equations for an index of refraction of 1.5. `Material::SetSpecular(0)` removes it |
| Mirrors | `Material::IsMirror()`: exact reflection |

The rasterizer uses simpler formulas (see [PBR Rendering](pbr_rendering.md)), so the same material can look a little different. The path tracer ignores ambient occlusion maps, because it calculates that effect.

### Glass

Glass reflects or refracts, at random, as the Fresnel equations say. It can be rough, and has its own index of refraction. A thin sheet (`Material::SetGlass()`) does not bend light: PBRT's `thindielectric`, glTF glass without a volume, and materials that only blend.

A ray towards a lamp cannot know how glass will bend it. So a lamp inside a glass globe would only be found by chance, which is very noisy. By default, there are two cases:

- **On the way to the camera**, directly or in mirrors, glass bends light.
- **Between a lamp and any other surface**, light goes straight through, and what the glass reflects is lost.

`--exact-glass` bends light everywhere. Use it to check the default. In the bathroom, both have the same average brightness, but the default has far fewer bright dots.

## Lights

| Light | How it is found |
|---|---|
| Meshes that glow | By triangle: bright and large ones are chosen more often. Textures count with their average |
| Sky of a PBRT scene | By pixel: bright ones are chosen more often |
| Directional, point, spot | One per hit, the one that would add most being the most likely. As bright as in the other views, and their size gives soft shadows |

- Lights of type `Area` are ignored, because they stand for meshes that glow.
- A PBRT area light shines only on its front, unless it is `twosided`. The other views show the glow on both sides.
- If a PBRT scene has a sky but no lights, the default ones are left out.
- Mirrors and glass do not show directional, point and spot lights, which have no surface to hit.

`SkyLight` uses PBRT's square layout, where every pixel covers the same solid angle. Equirectangular images are converted. Only skies of PBRT scenes are used, not the application's default environment.

## Accuracy

The references were rendered with Tungsten and come with the scenes. Only the one of the Cornell box is in the repository.

| Scene | Result |
|---|---|
| Cornell box, 1024×1024, 256 samples | Average within 0.04%, 95% of the blocks within 2.3% |
| Classroom, file as it is | About 20% brighter |
| Classroom, with the sun and metals of the original scene | Average within 1.2%, 95% of the blocks within 13%, mostly noise |
| Bathroom | By eye only. The reference has other walls, wood and pictures |

The classroom's `.pbrt` file lost two things when it was converted from the original: the sun has a radius of 5° there, and the metals are darker. The third row put both back in a temporary copy.

To compare an image with a reference, save it as a PFM:

```bash
./metagfx_compare_images reference.pfm image.pfm 0.01 0.12   # Limits for the average and for 95% of the blocks
```

The image has to be a multiple of the reference's size. Each pixel of the reference is compared with the average of a block.

## Performance

Release build on an Apple M3 with 8 cores:

| Scene | Size | Samples | Time |
|---|---|---|---|
| Cornell box | 512×512 | 64 | 3.4 s |
| Helmet | 900×700 | 64 | 2.2 s |
| Classroom | 1280×720 | 96 | 107 s |
| Bathroom | 800×800 | 256 | 175 s |

## Tests

The CPU tests run on GitHub on every system. They use cases whose result is known:

- **Energy**: no material reflects more than it receives. In a room that glows evenly, the brightness is emission / (1 − albedo). Clear glass and mirrors vanish under an even sky.
- **Reciprocity**: light can go both ways.
- **Sampling**: directions come as often as their probability says, and all ways to find light give the same average.
- **Lights**: brightness of area, directional, point and spot lights, and half of it where an edge hides half of the light.
- **Glass**: Snell's law, and how much light a pane lets through.

The GPU tests also compare `HitSurface` with the same expected values as `surface.glsl`. The [image tests](testing.md#image-tests) compare the Cornell box with its reference.

## Limitations

- **Noise**: indirect light needs hundreds of samples. Better sample patterns and denoising are planned for 7.4.
- **Rough metal is too dark**: light that bounces several times between microfacets is left out. A fully rough white metal reflects 31% from the front.
- **Rough glass** has no highlights of directional, point and spot lights.
- **Point and spot lights** fade as in the other views, which is not physical.
- **Camera exposure** of PBRT files (`iso`) is ignored. The bathroom asks for an image 6 times brighter.
- **Thin glass** ignores roughness, and any glTF `transmission` above 0 counts as glass.
- Alpha-tested surfaces are solid, and there are no bump maps.
