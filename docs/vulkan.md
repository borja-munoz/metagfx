# Vulkan implementation

Complete Vulkan backend for the RHI.

## Key Implementation Details

### Synchronization

The swap chain uses double-buffering with:
- **Image available semaphore**: Signals when image is ready to render
- **Render finished semaphore**: Signals when rendering is complete. There is one per swap chain image, not per frame: presenting may use it until that image is acquired again
- **In-flight fence**: Prevents CPU from getting too far ahead

### Memory Management

- Buffers use simple memory allocation (one allocation per buffer)
- Memory type selection based on usage flags
- CPU-visible memory is always coherent, so writes need no flush
- For production, consider using VMA (Vulkan Memory Allocator)

### Render Pass

MetaGFX currently uses the **legacy Vulkan render pass API** (`vkCmdBeginRenderPass` / `vkCmdEndRenderPass`), not the modern dynamic rendering extension (`VK_KHR_dynamic_rendering`).

**Current Implementation:**
- Render pass and framebuffer are created dynamically per-frame in `BeginRendering()`
- Simple single-subpass configuration with one color attachment
- Clear on load (`VK_ATTACHMENT_LOAD_OP_CLEAR`), store on finish (`VK_ATTACHMENT_STORE_OP_STORE`)
- Render pass and framebuffer are destroyed in the command buffer destructor
- Image barriers before the render pass wait for earlier uses of the attachments and change their layout from `UNDEFINED`, which discards the old contents. The render pass then starts in the attachment layout. Its own transition would not wait for the previous frame without a subpass dependency

**Design Rationale:**
The abstract RHI uses forward-thinking API names (`BeginRendering()` / `EndRendering()`) that mirror Vulkan 1.3's dynamic rendering, but the Vulkan backend implements this using traditional render passes for maximum compatibility. This approach:
- Works on all Vulkan 1.0+ implementations, including MoltenVK on macOS
- Provides a clean migration path to dynamic rendering in the future
- Keeps the RHI abstraction modern and future-proof

**Trade-offs:**
- Creating render passes and framebuffers per-frame has some CPU overhead
- Dynamic rendering (Vulkan 1.3+) would be slightly more efficient and eliminate this overhead
- For production, consider either caching render passes/framebuffers or migrating to `VK_KHR_dynamic_rendering`

**Future Optimization:**
A future milestone may add dynamic rendering support as an optional code path, using the legacy render pass API as a fallback for older drivers and MoltenVK.

### Pipeline State

- Vertex input layout matches shader inputs
- Dynamic viewport and scissor
- No descriptor sets yet (will add in Phase 2)
- Simple rasterization state

### Double-Buffered Uniform Buffers (Push Constants)

A critical rule for any buffer that is bound to **both** descriptor sets (frame 0 and frame 1) and written by the CPU every frame is that it must be **double-buffered** — one copy per frame in flight.

**Problem**: If a single `VulkanBuffer` is referenced by both `m_DescriptorSet[0]` and `m_DescriptorSet[1]`, the CPU may write new data to it while the GPU is still reading the old data for the previous frame. This creates a race condition.

**Symptoms**: Intermittent flickering correlated with moving the camera or changing model parameters. The bug is invisible when the written value is constant across frames (e.g., `materialFlags = 0` for untextured models) but visible when it changes (e.g., texture enable bitmask for complex materials).

**Solution**: Create one buffer per frame and bind each to its corresponding descriptor set:

```cpp
// Application.h
Ref<rhi::Buffer> m_ModelPushConstantBuffer[2];  // One per frame

// Application.cpp - creation
for (int frameIndex = 0; frameIndex < 2; ++frameIndex) {
    m_ModelPushConstantBuffer[frameIndex] = m_Device->CreateBuffer(desc);
    // Each descriptor set gets its own buffer
    m_DescriptorSet[frameIndex]->BindUniformBuffer(
        BINDING(api, ModelBindings::PUSH_CONSTANTS),
        m_ModelPushConstantBuffer[frameIndex], 0, sizeof(ModelPushConstants));
}

// Application.cpp - per-frame write
m_ModelPushConstantBuffer[m_CurrentFrame]->CopyData(&modelPushConst, sizeof(ModelPushConstants));
```

**Rule of thumb**: Any uniform buffer that contains per-frame mutable data and is referenced by a per-frame descriptor set must be double-buffered.

### Validation

`METAGFX_VALIDATION=1` turns on the validation layers, synchronization checks included. Errors are logged and counted, and the tests fail if there are any. MoltenVK can hide synchronization mistakes that Lavapipe reports. See [testing.md](testing.md#vulkan-validation).

Optional device features must be enabled when the device is created. `samplerAnisotropy` is, if the GPU supports it.

### Compute

- Compute work uses the graphics queue. `VulkanPipeline` keeps its bind point, so `BindPipeline()` and `BindDescriptorSet()` work for both kinds of pipeline.
- `BufferMemoryBarrier()` turns each `BufferAccess` into a stage and access mask. Vulkan is the only backend that needs these barriers, and MoltenVK can hide a missing one. Check new ones with the validation layers (see [testing.md](testing.md)).
- `SubmitAndWait()` uses its own fence, since those of the swap chain belong to the frames in flight.
- Pipelines share the ownership of their descriptor set layout (`VulkanDescriptorSetLayout`), so the set they were created with can be deleted before them.

### Ray Tracing

`DeviceInfo::rayTracing` is `Hardware` if the device has Vulkan 1.2, the extensions `VK_KHR_acceleration_structure`, `VK_KHR_ray_query` and `VK_KHR_deferred_host_operations`, and the features `accelerationStructure`, `rayQuery` and `bufferDeviceAddress`. Otherwise it is `Compute`, as on MoltenVK. All three extensions are enabled together or not at all, and the log tells which path is available.

`VulkanAccelerationStructure` builds and updates on the GPU, in the command buffer:

- **Barriers**: each build waits for earlier writes to its triangles and for shaders that still trace it. Later builds and shaders wait for the build. Callers add none.
- **Lifetimes**: a build needs scratch memory and, at the top level, a buffer of instances. Both are new for each build and belong to the command buffer, which also keeps the structures until the GPU has finished.
- **Addresses**: builds refer to buffers by device address. `BufferUsage::AccelerationStructureInput` creates buffers that have one, and it changes nothing on devices without ray tracing.
- **Functions** of the extensions are loaded when the device is created, into `VulkanContext::rayTracing`.
- **Shaders** need SPIR-V 1.4 or later for ray queries, so `_hardware` shaders are compiled with `--target-env vulkan1.2`.

The application and the tests run on Lavapipe with the validation layers. The GPU tests also pass on [an NVIDIA T4](testing.md#vulkan-on-a-real-gpu), without them. See [GPU Ray Tracing](ray_tracing.md) for how shaders use it, and [RHI](rhi.md#ray-tracing) for the mapping of the fields.

### Frame Counter Synchronization

`VulkanSwapChain` maintains its own `m_CurrentFrame` counter, which it advances **inside** `Present()` before returning. The application's `m_CurrentFrame` must be kept in sync with the swap chain's counter — not advanced independently — to avoid using the wrong descriptor set or buffer slot.

```cpp
// After Present(), read the swap chain's updated counter
auto vkSwapChain = std::static_pointer_cast<rhi::VulkanSwapChain>(swapChain);
m_CurrentFrame = vkSwapChain->GetCurrentFrame();
```

This ensures the application always uses the same frame index as the swap chain's fence/semaphore tracking.

## Vulkan Backend Classes

1. **VulkanDevice** - Main device implementation
   - Instance and device creation
   - Queue management
   - Command pool
   - Resource creation

2. **VulkanSwapChain** - Presentation
   - Swap chain creation and management
   - Image acquisition and presentation
   - Synchronization primitives
   - Resize handling (the old swap chain is destroyed before the new one is created, as MoltenVK shrinks the layer to 1x1 on destruction)

3. **VulkanBuffer** - GPU buffers
   - Buffer creation and memory allocation
   - CPU-GPU data transfer
   - Memory mapping

4. **VulkanTexture** - Images
   - Wrap swap chain images
   - Image views
   - (Custom texture creation stubbed for later)

5. **VulkanShader** - Shader modules
   - SPIR-V shader module creation
   - Entry point management

6. **VulkanPipeline** - Graphics and compute pipelines
   - Complete pipeline state
   - Vertex input layout
   - Rasterization, depth, blending states
   - Dynamic viewport and scissor

7. **VulkanCommandBuffer** - Command recording
   - Render pass management
   - Draw commands and compute dispatches
   - Pipeline binding
   - Viewport and scissor setting

8. **VulkanAccelerationStructure** - Ray tracing
   - Bottom and top levels
   - Builds and updates, with their barriers

## File Structure

```
include/metagfx/rhi/vulkan/
├── VulkanTypes.h
├── VulkanDevice.h
├── VulkanSwapChain.h
├── VulkanBuffer.h
├── VulkanTexture.h
├── VulkanShader.h
├── VulkanPipeline.h
├── VulkanAccelerationStructure.h
└── VulkanCommandBuffer.h

src/rhi/vulkan/
├── VulkanTypes.cpp
├── VulkanDevice.cpp
├── VulkanSwapChain.cpp
├── VulkanBuffer.cpp
├── VulkanTexture.cpp
├── VulkanShader.cpp
├── VulkanPipeline.cpp
├── VulkanAccelerationStructure.cpp
└── VulkanCommandBuffer.cpp

src/app/
├── triangle.vert           (GLSL source)
├── triangle.frag           (GLSL source)
├── triangle.vert.spv.inl   (Compiled SPIR-V)
└── triangle.frag.spv.inl   (Compiled SPIR-V)
```

## Shader Setup

1. Create the GLSL Shaders

2. Compile Shaders to SPIR-V

Compile the GLSL shaders to SPIR-V bytecode using `glslangValidator` (comes with Vulkan SDK):

```bash
cd src/app

# Compile vertex shader
glslangValidator -V triangle.vert -o triangle.vert.spv

# Compile fragment shader
glslangValidator -V triangle.frag -o triangle.frag.spv
```

3. Convert SPIR-V to C++ Include Files

Using Python:

```bash
chmod +x convert_spv.py
python3 convert_spv.py triangle.vert.spv triangle.vert.spv.inl
python3 convert_spv.py triangle.frag.spv triangle.frag.spv.inl
```

The `.inl` files will contain arrays of bytes like:

**`triangle.vert.spv.inl`:**
```cpp
0x03, 0x02, 0x23, 0x07, 0x00, 0x00, 0x01, 0x00, 0x0b, 0x00, 0x08, 0x00,
0x2e, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x11, 0x00, 0x02, 0x00,
// ... many more bytes ...
```
