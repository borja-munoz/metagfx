# Milestone 6.4: Vulkan Ray Queries – Implementation Plan

**Status**: Approved. Phases 1 and 2 complete. Phase 3: documentation and notebook written. All GPU tests passed on a Tesla T4 on Colab; a second run has to confirm that they used the hardware path. When the branch is merged, change `branch` in the notebook to `main`

## Goal

Vulkan traces rays with the driver's acceleration structures, as Metal does since Milestone 6.2, on every GPU that supports it. The compute path stays for the others.

| | Today | After |
|---|---|---|
| Vulkan with ray tracing hardware | Compute path | Hardware path, or compute to compare |
| Vulkan without it, MoltenVK included | Compute path | The same |
| Metal, WebGPU | | No change |

No new features appear in the image. Shadows, the debug view and the comparison with the CPU use the hardware path as soon as the device reports it. On this Mac, nothing changes.

**Exit criteria**: on Lavapipe, with the validation layers and without errors, the ray tracing tests pass on both paths, and the image tests give the approved images on both paths. MoltenVK, Metal and WebGPU behave as before.

**What this cannot show**: speed, and how real drivers behave. Lavapipe runs on the CPU. The documentation will say so until someone runs it on a real GPU (Phase 3).

## Findings

### Lavapipe has everything

Checked in the Ubuntu 26.04 container, the same system as the GitHub job. Mesa 26.2.4 reports `accelerationStructure`, `rayQuery` and `bufferDeviceAddress`, and offers `VK_KHR_acceleration_structure`, `VK_KHR_ray_query` and `VK_KHR_deferred_host_operations`. Building structures crashes with 128-bit vectors, as on ARM, because of a [known bug](https://gitlab.freedesktop.org/mesa/mesa/-/issues/16641). `LP_NATIVE_VECTOR_WIDTH=256` avoids it.

### Most of the work exists

- `AccelerationStructure.h` was designed for both APIs. `docs/rhi.md` already lists the Vulkan counterpart of each field.
- The hardware shaders are SPIR-V with `SPV_KHR_ray_query`. Vulkan can load them directly; Metal is the one that needs a translation.
- `HardwareRayTracingScene`, the debug view, the shadows and the tests only look at `DeviceInfo::rayTracing`. They need no Vulkan code.

### What Vulkan needs and Metal did not

| Point | Solution |
|---|---|
| Buffers are given by address | Memory allocated with the device address flag, and two more usage flags, only for `AccelerationStructureInput` buffers and only if the feature is on |
| Functions are not in the loader | Loaded with `vkGetDeviceProcAddr` |
| Builds need barriers | The build command adds them: bottom level → top level → shaders. The RHI promises that callers need none |
| Scratch and instance buffers must live until the GPU has finished | Kept by the command buffer, as it does with render passes |
| Scratch memory has an alignment | `minAccelerationStructureScratchOffsetAlignment`. 8 on Lavapipe, often more on GPUs, so tests there cannot find a mistake. The address is always rounded up to it |
| The top level refers to the others by address | The structure keeps them alive |

### Rays that are not finite

`trace_bvh.glsl` rejects them, but `trace_hardware.glsl` does not, since Metal does not mind. Vulkan forbids them, and a real driver could lose the device. The hardware path gets the same check. This changes the Metal shaders too, so their speed is measured again.

### Front faces

`docs/rhi.md` leaves open which side Vulkan considers the front. The tests compare `frontFace` with the CPU, so Lavapipe will answer it. If it is the other one, the instances get `VK_GEOMETRY_INSTANCE_TRIANGLE_FLIP_FACING_BIT_KHR`.

---

## Phase 1 – Acceleration Structures

- **Device**: enable the three extensions and their features if all are available, on Vulkan 1.2 or later, and report `Hardware`. Otherwise everything stays as it is.
- **`VulkanAccelerationStructure`**, with the build and update commands.
- **Buffers and descriptor sets**: device addresses, and the acceleration structure type.
- **Shaders**: the check for rays that are not finite.
- **Tests**: the existing ones run on the new path without changes. A new one builds and traces in the same command buffer, and drops what the GPU still needs, to test barriers and lifetimes.

**Exit criteria**: all GPU tests pass on Lavapipe with validation, and on the Mac.

## Phase 2 – Application and Automated Runs

- **Application**: shadows, debug view, side by side view, moving instances, and changes of model and backend on the new path.
- **Option** `--ray-tracing compute|hardware`, so that the image tests can choose. Without it, hardware is used where available, as today. Asking for hardware on a device without it is an error.
- **Image tests**: `cornell_box_traced` and `subdivision_both` run on both paths, against the same approved images. The user has nothing new to approve.
- **GitHub**: the Linux job covers both paths.

**Exit criteria**: the same images on both paths, on Lavapipe and on Metal.

## Phase 3 – Real Hardware and Documentation

**Google Colab** (NVIDIA T4): a notebook that clones the public repository, builds it and runs the GPU tests, which need no window. The user opens and runs it. Nobody has confirmed that ray queries work there, so it may fail without holding up the milestone.

MoltenVK on this Mac has to wait: [pull request #2771](https://github.com/KhronosGroup/MoltenVK/pull/2771), which adds ray queries, is still open. Trying it now would mean building unreviewed code.

- **Documentation**: `docs/ray_tracing.md`, `docs/rhi.md`, `docs/vulkan.md`, `docs/testing.md`, with what was and was not tried on real hardware.

**Exit criteria**: the documentation is complete and the result on Colab is written down.

---

## Out of Scope

- Ray tracing pipelines and shader binding tables. Ray queries cover what the renderer needs
- Compaction of acceleration structures, and building them on the CPU
- Alpha-tested surfaces and tinted glass
- Choosing among several GPUs: the first one is still used, unless Colab needs it

## Risks

| Risk | Mitigation |
|---|---|
| Lavapipe accepts mistakes that GPUs do not | Validation layers with synchronization checks. Phase 3 |
| Lavapipe is slow with 16 rays per pixel | The compute path already takes about 2 s for all images. If the new one is much slower, fewer rays in the tests |
| Hits differ slightly at edges, as between any two tracers | The tests already allow a few, as for Metal |
| The change breaks devices without ray tracing | MoltenVK is one. All tests run on it |

## Files

| File | Phase |
|---|---|
| `include/metagfx/rhi/vulkan/VulkanAccelerationStructure.h`, `src/rhi/vulkan/VulkanAccelerationStructure.cpp` (new) | 1 |
| `src/rhi/vulkan/Vulkan{Device,Buffer,CommandBuffer,DescriptorSet,Types}.cpp`, `src/rhi/CMakeLists.txt` | 1 |
| `src/renderer/trace_hardware.glsl` and the shaders that include it | 1 |
| `tests/RayTracingTests.cpp` | 1 |
| `src/app/main.cpp`, `Application.{h,cpp}`, `ApplicationRayQuery.cpp` | 2 |
| `tests/image_tests.sh`, `.github/workflows/ci.yml` | 2 |
| `docs/` | 3 |

## Decisions

1. Hardware is the default on Vulkan wherever the device offers it, as on Metal.
2. Google Colab will be tried in Phase 3.
3. MoltenVK waits until its pull request is merged.
