# Testing

```bash
cmake .. -DMETAGFX_BUILD_TESTS=ON
cmake --build . --target metagfx_tests metagfx_gpu_tests
./bin/metagfx_tests       # CPU: intersections and BVH
./bin/metagfx_gpu_tests   # GPU: compute shaders and ray tracing, on every backend of the build
```

The GPU tests create the device without a window, so they need no display. They fail if the backend reports a validation error, even when the results are right.

## Vulkan validation

| Variable | Effect |
|---|---|
| `METAGFX_VALIDATION=1` | Turns on the validation layers, synchronization included. Works for the application too |
| `VK_LAYER_SYNCVAL_SHADER_ACCESSES_HEURISTIC=1` | Also finds missing barriers between compute shaders |

Without the second variable, a missing barrier goes unnoticed. The layers of Ubuntu 24.04 (1.3.275) do not find it either way, those of 26.04 (1.4.341) do.

If validation is requested and the layers are not installed, that counts as an error.

## GitHub Actions

`.github/workflows/ci.yml` runs on every push and pull request:

| Job | Runs |
|---|---|
| Linux, Vulkan on Lavapipe | Build, CPU tests, GPU tests with validation |
| macOS, Metal | Build, CPU tests, GPU tests on the compute path |
| Windows, Vulkan | Build and CPU tests |

Lavapipe is a Vulkan driver that runs on the CPU, so the Linux job needs no GPU. The virtual GPU of the macOS job has no hardware ray tracing.

## Not covered

- WebGPU: Dawn would have to be built first. Run its tests locally
- Hardware ray tracing on Metal: run the tests on a Mac that supports it
- The rendered image: there is no automated comparison
