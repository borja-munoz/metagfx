# Testing

```bash
cmake .. -DMETAGFX_BUILD_TESTS=ON
cmake --build . --target metagfx_tests metagfx_gpu_tests
./bin/metagfx_tests       # CPU: intersections, BVH, texture packing and the path tracer
./bin/metagfx_gpu_tests   # GPU: compute shaders, texture arrays, ray tracing and materials at hits, on every backend of the build
```

The GPU tests create the device without a window, so they need no display. They fail if the backend reports a validation error, even when the results are right.

## Strategy

No single machine runs every backend, and GitHub's free runners have no GPU for ray tracing. So the automated runs use software drivers where they can, and a Mac covers the rest by hand:

| Backend | Linux | macOS | Windows |
|---|---|---|---|
| Vulkan | **Automated**: all tests on Lavapipe, with validation, on both ray tracing paths. By hand: [a notebook](#vulkan-on-a-real-gpu) for NVIDIA | By hand, through MoltenVK | **Automated**: build and CPU tests. Never run on a GPU |
| Metal | - | **Automated**: CPU and GPU tests, compute path. By hand: hardware ray tracing and image tests | - |
| WebGPU | Not tested | By hand | Not tested |
| Direct3D 12 | - | - | Planned for Milestone 8.1, on WARP |

- **Lavapipe** is a Vulkan driver that runs on the CPU. With the validation layers, it finds mistakes that MoltenVK hides. It also supports Vulkan ray queries, so both ray tracing paths are tested.
- **WARP** is the same for Direct3D 12, from Microsoft.
- **The CPU path tracer** is tested against results that are known, and against a render from another program. It does not need a GPU, so every system runs its tests.
- **The CPU BVH is the reference** for rays: GPU tests compare every backend and path with it. It is tested against checking every triangle.
- **One set of approved images** is used for all backends, so they are also compared with each other.

Before merging a change of the renderer, run the CPU tests, the GPU tests, and the image tests with `vulkan`, `metal` and `webgpu` on a Mac with hardware ray tracing. [The roadmap review](../claude/roadmap_review.md) has the alternatives that were considered.

## Image tests

```bash
cmake --build . --target metagfx metagfx_compare_images
../tests/image_tests.sh bin vulkan   # Or metal, webgpu
```

The application renders these images to files, which are compared with the approved images in `tests/images`:

| Image | Approved image | Covers |
|---|---|---|
| `cornell_box_traced` | The same | Area light, soft ray-traced shadows |
| `cornell_box_colors` | `cornell_box_traced` | The ray-traced view has to match the rasterizer |
| `helmet_colors` | The same | The ray-traced view with every kind of texture |
| `subdivision_maps` | The same | Shadow maps |
| `subdivision_both` | The same | Both methods in one image, hard edges |
| `cornell_box_path_traced` | `cornell_box_reference.pfm` | The [CPU path tracer](path_tracing.md), against a render from Tungsten |

A test fails if more than 0.2% of the pixels differ by more than 8 of 255 in any channel, or if there are validation errors. The images were made with Metal. The other backends and Lavapipe give the same ones, except for a pixel or two.

The path-traced image is noisy, so it is compared by averages: the whole image has to be within 1% of the reference, and 95% of its 4×4 blocks within 12%. It does not depend on the backend.

If a change of the image is intended, look at the new one in the output folder (`image_tests`) and copy it to `tests/images`. On GitHub, the output of a failed run can be downloaded from its page.

These options of the application also work on their own: `--scene`, `--backend`, `--size`, `--shadows maps|traced|both`, `--rays`, `--ray-tracing compute|hardware`, `--view`, `--screenshot`, `--path-trace` and `--exact-glass`. [GPU Ray Tracing](ray_tracing.md#in-the-application) lists the modes of `--view`.

The ray-traced images use the compute path, which every backend has. To test the hardware path too, against the same approved images:

```bash
RAY_TRACING="compute hardware" ../tests/image_tests.sh bin metal
```

The Linux job on GitHub does this. Asking for hardware on a device without it is an error, so a run cannot pass on the wrong path.

## Vulkan validation

| Variable | Effect |
|---|---|
| `METAGFX_VALIDATION=1` | Turns on the validation layers, synchronization included. Works for the application too |
| `VK_LAYER_SYNCVAL_SHADER_ACCESSES_HEURISTIC=1` | Also finds missing barriers between compute shaders |

Without the second variable, a missing barrier goes unnoticed. The layers of Ubuntu 24.04 (1.3.275) do not find it either way, those of 26.04 (1.4.341) do.

If validation is requested and the layers are not installed, that counts as an error.

## Lavapipe on ARM

Lavapipe crashes when it builds acceleration structures if its vectors are not 256 bits wide, as in a container on a Mac ([Mesa issue 16641](https://gitlab.freedesktop.org/mesa/mesa/-/issues/16641), seen with Mesa 26.2.4). Set `LP_NATIVE_VECTOR_WIDTH=256` to avoid it. The GitHub job does so too.

## Vulkan on a real GPU

[`tests/colab_gpu_tests.ipynb`](../tests/colab_gpu_tests.ipynb) runs the GPU tests on Google Colab, whose free T4 has ray tracing cores. Open it in Colab, choose the T4 and run all cells. It looks for a Vulkan driver with ray queries, builds the project from GitHub and prints a summary.

On 2027-01-01, all 9 GPU tests of Milestone 7.1 passed on a Tesla T4 (driver 580.82.07, Ubuntu 24.04), on both ray tracing paths. The driver offers ray queries without installing anything. The notebook fails if the device does not offer the hardware path.

It does not measure speed, and does not run the image tests, which need a window. Colab does not allow automated use, so it cannot be part of the GitHub runs.

## GitHub Actions

`.github/workflows/ci.yml` runs on every push and pull request:

| Job | Runs |
|---|---|
| Linux, Vulkan on Lavapipe | Build, CPU tests, GPU tests and image tests with validation. The image tests use a virtual display (Xvfb) |
| macOS, Metal | Build, CPU tests, GPU tests on the compute path |
| Windows, Vulkan | Build and CPU tests |

Lavapipe is a Vulkan driver that runs on the CPU, so the Linux job needs no GPU. The virtual GPU of the macOS job has no hardware ray tracing.

- **Versions**: the Linux job needs Ubuntu 26.04 for its newer validation layers.
- **Speed**: Linux and macOS keep compiled files between runs with ccache. A new push stops the previous run of the same branch.
- **When the Linux job fails**: the same can be run in a local Ubuntu 26.04 container, with the packages and commands from the workflow. That is quicker than waiting for GitHub.

## Not covered

- WebGPU: Dawn would have to be built first. Run its tests locally
- The application on real Vulkan drivers for Linux and Windows. Only the GPU tests have run on one, from NVIDIA
- Hardware ray tracing on Metal: run the tests on a Mac that supports it
- The UI, mirrors, and scenes other than those of the image tests
