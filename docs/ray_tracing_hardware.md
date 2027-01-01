# Ray Tracing Hardware

What GPUs and graphics APIs offer for ray tracing as of January 2027, and what MetaGFX uses or plans to use. [GPU Ray Tracing](ray_tracing.md) describes the implementation.

**In short**: MetaGFX needs two things from the hardware, acceleration structures and ray queries, and every vendor offers both. Newer features mostly address very large scenes, foliage, hair and the cost of shading many different materials. Of those, a few will be worth adding with the path tracer.

## What the hardware does

| Step | Who does it | In MetaGFX |
|---|---|---|
| Building the BVH | The driver. In Mesa's Vulkan drivers this is a set of compute shaders, not a dedicated unit | Driver, or the [CPU BVH](bvh.md) for the compute path |
| Testing boxes and triangles | Dedicated units on every GPU with ray tracing | Hardware, or `trace_bvh.glsl` |
| Walking through the BVH | Dedicated units on NVIDIA, Intel and Apple. A shader with special instructions on AMD | Hardware, or `trace_bvh.glsl` |
| Moving rays into an instance's space | Dedicated units on newer GPUs (RDNA 4, M5) | Hardware, or `trace_bvh.glsl` |
| Deciding about transparent texels | A shader, unless there are opacity micromaps | Not supported: every surface blocks rays |
| Shading the hit | Shaders. Newer GPUs can group similar hits first | Shaders |

The format of an acceleration structure is private to each driver. An application cannot read it, or give the hardware its own BVH. This is why the compute path needs a separate one.

### By vendor

| Vendor | First with ray tracing | Later additions |
|---|---|---|
| NVIDIA | RTX 20 (Turing): traversal, box and triangle tests | RTX 40 (Ada): opacity micromap unit, reordering of shader threads. RTX 50 (Blackwell): twice the triangle tests, a unit for clusters of triangles, spheres swept along lines for hair |
| AMD | RX 6000 (RDNA 2): only box and triangle tests | RX 7000 (RDNA 3): help with the traversal stack. RX 9000 (RDNA 4): 8 boxes per node, rotated boxes, two intersection engines, instance transforms. A shader still drives the traversal |
| Intel | Arc A (Xe): traversal, box and triangle tests, sorting of shader threads | Arc B (Xe2): 18 box tests per cycle, two triangle units, a larger cache. Xe3: opacity of parts of a triangle |
| Apple | Dedicated units since M3 and A17 Pro. The API works from the Apple6 family on, older than the units | M4: twice as fast, according to Apple. M5: instance transforms and intersection function lookup |
| Phones | Arm Immortalis-G715, Qualcomm Adreno 740, Samsung Xclipse 920 | Arm recommends ray queries there |

Vendors' speed claims are their own. None was measured here, except on an [Apple M3](ray_tracing.md#performance).

## What the APIs offer

| Feature | Vulkan | Direct3D 12 | Metal | WebGPU |
|---|---|---|---|---|
| Acceleration structures, two levels | `VK_KHR_acceleration_structure` | DXR 1.0 | Yes | [Proposal](https://github.com/gpuweb/gpuweb/pull/11054) |
| **Ray queries**: a loop in any shader | `VK_KHR_ray_query` | DXR 1.1 | `intersection_query` | [Proposal](https://github.com/gpuweb/gpuweb/pull/11056) |
| **Ray tracing pipelines**: one shader per material, called by the driver | `VK_KHR_ray_tracing_pipeline` | DXR 1.0 | Intersector with function tables | No |
| Updating in place, compaction | Yes | Yes | Yes | No |
| Reading the triangle that was hit | `VK_KHR_ray_tracing_position_fetch` | Not checked | Data stored per primitive | No |
| Opacity micromaps | `VK_KHR_opacity_micromap` | DXR 1.2 | Not found | No |
| Reordering shader threads | `VK_EXT_ray_tracing_invocation_reorder` | DXR 1.2 | Done by the hardware, for the intersector | No |
| Clusters of triangles, partitioned top level | NVIDIA only (`VK_NV_cluster_acceleration_structure`, `VK_NV_partitioned_acceleration_structure`) | Preview since October 2026 | Not found | No |
| Hair | NVIDIA only (`VK_NV_ray_tracing_linear_swept_spheres`) | Not checked | Curves | No |
| Motion blur | NVIDIA only (`VK_NV_ray_tracing_motion_blur`) | Not checked | Yes | No |

- **WebGPU**: both proposals were opened by the end of 2026 and are not merged. Until they are accepted and implemented, the compute path is the only way there.
- **DXR 1.2** requires Shader Model 6.9. Every driver must accept reordering, but may ignore it. When Microsoft released opacity micromaps in February 2026, only NVIDIA supported them.

### Ray queries or pipelines

| | Ray queries | Pipelines |
|---|---|---|
| Where | Any shader, fragment shaders included | Their own kind of shader |
| Shading | The shader finds the material itself | The driver calls the shader of the material |
| Reordering | Not available through the API | Available |
| Effort | Small. SPIRV-Cross translates them for Metal | A shader table, and a new kind of pipeline in the RHI |

Ray queries fit MetaGFX: shadows are traced in `model.frag`, all materials share one shader, and the same GLSL works on the compute path.

## What MetaGFX includes

| Feature | State | Where |
|---|---|---|
| Acceleration structures, built on the GPU | Metal ✅, Vulkan ✅, Direct3D 12 planned | 6.2, 6.4, 8.2 |
| Ray queries in compute and fragment shaders | Metal ✅, Vulkan ✅, Direct3D 12 planned | 6.2, 6.4, 8.2 |
| Instances | ✅ | 6.2 |
| Updating in place | In the RHI and tested, not used by the application | 6.2 |
| Stopping at the first hit, for shadows | ✅ | 6.2 |
| Compute path for everything else | ✅ | 6.2 |
| Materials and textures at a hit | ✅ [On every backend](ray_tracing.md#materials-at-a-hit) | 7.1 |
| Path tracing with ray queries | Planned | 7.3 |
| Denoising | Planned, with Intel Open Image Denoise | 7.4 |

### Worth adding later

The first three are in the [roadmap](../claude/metagfx_roadmap.md). The others depend on what the path tracer shows.

| Feature | Why | When |
|---|---|---|
| **Alpha-tested surfaces** | Leaves and fences are solid to rays today. A ray query can ask the shader about each candidate, on every path | After 7.1, which makes textures available to rays |
| **Compaction** | Less memory for structures that never change. The bathroom uses 50 MB on Metal. Vulkan, Direct3D 12 and Metal have it | 11.1 |
| **One structure per mesh** | The whole model is one structure today, so moving a single object means building everything again | 10.3, or earlier with animation |
| **Opacity micromaps** | Make alpha testing cheaper. They need alpha testing first, and a tool that creates them from textures | If alpha testing turns out to be slow |
| **Ray tracing pipelines with reordering** | Can help when neighboring rays hit very different materials | Only if 7.3 shows that shading is the bottleneck |

### Not planned

| Feature | Why not |
|---|---|
| Clusters and partitioned top level | For scenes with very many triangles that change their detail every frame. PBRT scenes are static and much smaller. The cross-vendor version is still a preview |
| Curves and swept spheres | The PBRT parser does not load `curve` shapes. Useful if hair is ever wanted |
| Motion blur | The PBRT parser does not load moving objects |
| Vendor-only extensions | Each would work on one vendor, and there is no such GPU to test them on |

## Limits of this overview

Facts come from the documents below. Independent measurements exist only for AMD and Intel (Chips and Cheese). "Not found" means that none of the documents mentions it, and "not checked" that nobody looked. Qualcomm, Arm and Samsung were only covered briefly.

## Sources

- **NVIDIA**: [RTX Blackwell architecture](https://images.nvidia.com/aem-dam/Solutions/geforce/blackwell/nvidia-rtx-blackwell-gpu-architecture.pdf)
- **AMD**: [RDNA 4's ray tracing, Chips and Cheese](https://old.chipsandcheese.com/?p=35892), [RDNA 4 at Hot Chips 2025, ServeTheHome](https://www.servethehome.com/amd-rdna-4-gpu-architecture-at-hot-chips-2025/)
- **Intel**: [Ray tracing on the Arc B580, Chips and Cheese](https://chipsandcheese.com/p/raytracing-on-intels-arc-b580), [developer guide](https://www.intel.com/content/www/us/en/developer/articles/guide/real-time-ray-tracing-in-games.html)
- **Apple**: [M3 and A17 Pro](https://developer.apple.com/videos/play/tech-talks/111375/), [M5 and A19](https://developer.apple.com/videos/play/tech-talks/111431/), [Metal feature tables](https://developer.apple.com/metal/Metal-Feature-Set-Tables.pdf)
- **Phones**: [Arm Immortalis-G715](https://developer.arm.com/community/arm-community-blogs/b/mobile-graphics-and-gaming-blog/posts/arm-immortalis-g715-developer-overview), [Qualcomm](https://www.qualcomm.com/news/onq/2023/05/hardware-accelerated-ray-tracing-improves-lighting-effects-in-mobile-gaming), [Samsung and others](https://9to5google.com/2022/06/28/arm-immortalis-gpu-ray-tracing-android/?extended-comments=1)
- **Vulkan**: [registry](https://github.com/KhronosGroup/Vulkan-Docs/blob/main/xml/vk.xml) (header version 372), [ray tracing guide](https://docs.vulkan.org/guide/latest/extensions/ray_tracing.html), [opacity micromaps](https://docs.vulkan.org/features/latest/features/proposals/VK_KHR_opacity_micromap.html)
- **Direct3D 12**: [opacity micromaps](https://devblogs.microsoft.com/directx/d3d12-opacity-micromaps/), [shader execution reordering](https://devblogs.microsoft.com/directx/shader-execution-reordering/), [clusters and partitioned top level](https://devblogs.microsoft.com/directx/clas-ptlas-preview/)

---

**See Also**:
- [GPU Ray Tracing](ray_tracing.md) - How MetaGFX traces rays
- [RHI](rhi.md#ray-tracing) - Acceleration structures in the RHI
- [Roadmap](../claude/metagfx_roadmap.md)
