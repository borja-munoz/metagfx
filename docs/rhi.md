# RHI Abstract Interfaces

The **Render Hardware Interface (RHI)** is an abstraction layer that allows the renderer to work with multiple graphics APIs (Vulkan, D3D12, Metal, WebGPU) through a unified interface.

## Design Principles

### 1. API-Agnostic Design
All interfaces use common terminology that maps naturally to all target APIs:
- **Vulkan**: Direct mapping to VkDevice, VkBuffer, VkCommandBuffer, etc. ✅ **Implemented**
- **Metal**: Maps to MTL::Device, MTL::Buffer, MTL::CommandBuffer (via metal-cpp) ✅ **Implemented**
- **WebGPU**: Maps to wgpu::Device, wgpu::Buffer, wgpu::CommandEncoder (Dawn) ✅ **Implemented**
- **D3D12**: Maps to ID3D12Device, ID3D12Resource, ID3D12GraphicsCommandList (planned)

### 2. Modern Graphics Concepts
- Explicit resource lifetimes (no hidden state)
- Clear separation of resources and their usage
- Command buffer recording model
- Descriptor-based binding (to be added in later milestones)

### 3. Minimal but Complete
The interfaces include only what's needed for:
- Basic rendering (Milestone 1.3)
- Material system (Phase 2)
- Advanced rendering (Phase 7-8)

Additional features are added as needed. For example, compute shaders can write to storage buffers but not to textures, because nothing needs that yet.

### 4. Type Safety
- Strong typing with enums and structs
- No void pointers in public interfaces
- Clear ownership with Ref<T> smart pointers

## Usage Pattern

Here's how the RHI will be used in practice:

```cpp
// 1. Create device
auto device = CreateGraphicsDevice(GraphicsAPI::Vulkan, windowHandle);

// 2. Create resources
auto buffer = device->CreateBuffer(bufferDesc);
auto shader = device->CreateShader(shaderDesc);
auto pipeline = device->CreateGraphicsPipeline(pipelineDesc);

// 3. Record commands
auto cmd = device->CreateCommandBuffer();
cmd->Begin();
cmd->BeginRendering(colorTargets, depthTarget, clearValues);
cmd->BindPipeline(pipeline);
cmd->BindVertexBuffer(buffer);
cmd->Draw(vertexCount);
cmd->EndRendering();
cmd->End();

// 4. Submit and present
device->SubmitCommandBuffer(cmd);
device->GetSwapChain()->Present();
```

## Core Types and Enumerations (`Types.h`)

- **GraphicsAPI**: Enumeration of supported APIs
- **BufferUsage**: Vertex, Index, Uniform, Storage buffers
- **MemoryUsage**: GPU-only, CPU-to-GPU, GPU-to-CPU access patterns
- **ShaderStage**: Vertex, Fragment, Compute, etc.
- **Format**: Comprehensive texture and buffer formats
- **PrimitiveTopology**: Triangle lists, strips, lines, points
- **Pipeline State**: Rasterization, depth/stencil, blending

## Abstract Interfaces

1. **GraphicsDevice** - Main device interface
   - Device creation and information
   - Resource creation (buffers, textures, shaders, pipelines)
   - Command buffer management, for frames and for work outside them (`SubmitAndWait()`)
   - Synchronization

2. **Buffer** - GPU buffer abstraction
   - Mapping for CPU access
   - Data upload
   - Usage and size queries

3. **Texture** - Texture/image abstraction
   - Dimensions and format queries
   - Supports sampling and rendering targets
   - Depth textures for shadow mapping

4. **Sampler** - Texture sampling configuration
   - Filtering modes (linear, nearest)
   - Address modes (repeat, clamp, mirror)
   - Comparison samplers for shadow mapping

5. **Framebuffer** - Render target abstraction
   - Color and depth attachments
   - Used for off-screen rendering (shadow maps, post-processing)
   - Depth-only framebuffers for shadow mapping

6. **Shader** - Shader module abstraction
   - Stage identification
   - Bytecode management

7. **Pipeline** - Graphics or compute pipeline state
   - Combines shaders, vertex layout, rasterization state
   - Depth/stencil and blending configuration

8. **CommandBuffer** - Command recording
   - Begin/End recording
   - Render pass management
   - Pipeline binding
   - Viewport and scissor
   - Draw commands (indexed and non-indexed)
   - Compute dispatches
   - Buffer copies and barriers

9. **SwapChain** - Presentation
   - Back buffer access
   - Present to screen
   - Resize handling

10. **AccelerationStructure** - Hardware ray tracing (see below)

## Without a Window

`CreateGraphicsDevice(api, nullptr)` creates a device that cannot present: `GetSwapChain()` returns null. The GPU tests use it. `GetValidationErrorCount()` returns the errors reported so far by the Vulkan validation layers or by Dawn.

## Texture Arrays

`TextureType::Texture2DArray` is a list of 2D images of the same size and format in one texture, which shaders read as `sampler2DArray`:

```cpp
TextureDesc desc;
desc.type = TextureType::Texture2DArray;
desc.width = desc.height = 1024;
desc.arrayLayers = 4;  // Up to 256 on every API. 1 is an array too
```

`UploadData()` takes all layers, one after the other. `DeviceInfo::maxTextureSize` is the largest width and height of a 2D texture. `tests/TextureArrayTests.cpp` has an example. [Ray tracing](ray_tracing.md#textures) uses arrays to reach all textures of a model.

## Compute

```cpp
ComputePipelineDesc desc;
desc.shader = shader;  // ShaderStage::Compute
desc.descriptorSetLayout = descriptorSet;  // Any set with the same bindings. It may be deleted afterwards
auto pipeline = device->CreateComputePipeline(desc);

cmd->BindPipeline(pipeline);  // Outside BeginRendering/EndRendering, and before the descriptor set
cmd->BindDescriptorSet(pipeline, descriptorSet);
cmd->Dispatch(groupsX, groupsY);  // In workgroups, whose own size is set by the shader
cmd->BufferMemoryBarrier(results, BufferAccess::ComputeWrite, BufferAccess::FragmentRead);
```

- **Storage buffers**: `StorageBuffer` is read-only in shaders, which must declare it `readonly`. `ReadWriteStorageBuffer` is for compute shaders only.
- **Barriers**: `BufferMemoryBarrier()` takes the previous and the next access. Only Vulkan needs it, but call it for every backend.
- **Settings** go in uniform buffers. Push constants are not supported in compute shaders.
- **Outside a frame**: `SubmitAndWait()` submits uploads or queries without presenting, and returns when the GPU has finished.
- **Reading back**: copy to a `GPUToCPU` buffer (`CopyBuffer()`, or `CopyTextureToBuffer()` for a rendered image) with a barrier to `HostRead`, submit with `SubmitAndWait()`, then `Map()`.
- **Size**: a shader can use buffers of up to `DeviceInfo::maxStorageBufferSize`.
- Avoid `.length()` on buffer arrays: SPIRV-Cross needs an extra buffer for it on Metal.

`tests/ComputeTests.cpp` has a complete example.

## Ray Tracing

[GPU Ray Tracing](ray_tracing.md) explains how shaders trace rays on every backend. This section covers what the RHI offers for it.

`DeviceInfo::rayTracing` tells how a device can trace rays:

| Value | Meaning | Backends |
|---|---|---|
| `None` | No support | |
| `Compute` | Compute shaders trace the arrays of `SceneBVH` from storage buffers | WebGPU, and Vulkan and Metal without ray tracing |
| `Hardware` | `AccelerationStructure` is available. So is everything that `Compute` offers | Vulkan with `VK_KHR_ray_query`, Metal from macOS 12, if the GPU supports it |

`AccelerationStructure` is for hardware only. The [BVH](bvh.md) belongs to the scene layer, above the RHI, so a compute backend could not build one from GPU buffers.

```cpp
AccelerationStructureDesc desc;
desc.geometries = { geometry };  // Vertex and index buffers with BufferUsage::AccelerationStructureInput
auto mesh = device->CreateAccelerationStructure(desc);

desc = {};
desc.level = AccelerationStructureLevel::Top;
desc.maxInstanceCount = 100;
auto scene = device->CreateAccelerationStructure(desc);

cmd->BuildAccelerationStructure(mesh);  // Outside BeginRendering/EndRendering
cmd->BuildAccelerationStructure(scene, instances);
```

Compute and fragment shaders receive the top level through `DescriptorType::AccelerationStructure`. `UpdateAccelerationStructure()` changes a structure in place after its vertices or instances moved. The tests cover it, but the application does not use it yet.

How the fields map to each API:

| RHI | Vulkan | Metal |
|---|---|---|
| Vertex buffer, offset | `vertexData` (device address) | `setVertexBuffer`, `setVertexBufferOffset` |
| `vertexStride` | `vertexStride` | `setVertexStride` |
| `vertexCount` | `maxVertex` = count - 1 | Not needed |
| Positions | `VK_FORMAT_R32G32B32_SFLOAT` | `AttributeFormatFloat3` |
| Index buffer, offset | `indexData`, `VK_INDEX_TYPE_UINT32` | `setIndexBuffer`, `setIndexBufferOffset`, `IndexTypeUInt32` |
| `indexCount` | `primitiveCount` = count / 3 | `setTriangleCount` = count / 3 |
| `opaque` | `VK_GEOMETRY_OPAQUE_BIT_KHR` | `setOpaque` |
| Instance `transform` | Row-major 3×4 matrix | Column-major 4×3 matrix |
| `bottomLevel` | Device address | Index into `setInstancedAccelerationStructures` |
| `customIndex` | `instanceCustomIndex` (24 bits) | `userID`, with the `UserID` instance descriptor |
| `mask` | `mask` | `mask` |
| `PreferFastTrace` | `PREFER_FAST_TRACE` | The default |
| `PreferFastBuild` | `PREFER_FAST_BUILD` | `AccelerationStructureUsagePreferFastBuild` |
| `AllowUpdate` | `ALLOW_UPDATE` | `AccelerationStructureUsageRefit` |
| Update | Build in `UPDATE` mode, onto itself | `refitAccelerationStructure`, without a destination |

Notes on the implementations:

- **Front side**: on Metal, the backend leaves the winding option of the instances at its default. Its name suggests otherwise, but `TriangleFrontFacingWindingCounterClockwise` swaps front and back for our meshes. Vulkan's default is right too, tested on Lavapipe.
- **Scratch memory and instance buffers** stay inside the backends, because their size and alignment rules differ.
- **Metal** needs `useResource` for every bottom-level structure when tracing. The backend calls it when binding the top level.
- **Barriers** are not needed around builds. The Vulkan backend adds them, and Metal tracks the resources itself.
- **Vulkan** details are in [vulkan.md](vulkan.md#ray-tracing).

## File Structure

```
include/metagfx/rhi/
├── Types.h              (Core types, enums, structs)
├── GraphicsDevice.h     (Main device interface)
├── Buffer.h             (Buffer abstraction)
├── Texture.h            (Texture abstraction)
├── Sampler.h            (Sampler abstraction)
├── Framebuffer.h        (Framebuffer abstraction)
├── Shader.h             (Shader abstraction)
├── Pipeline.h           (Pipeline abstraction)
├── CommandBuffer.h      (Command recording)
├── AccelerationStructure.h (Hardware ray tracing)
└── SwapChain.h          (Swap chain interface)

src/rhi/
├── GraphicsDevice.cpp   (Factory function implementation)
├── AccelerationStructure.cpp (Behavior without hardware ray tracing)
├── vulkan/              (Vulkan backend - see vulkan.md)
├── metal/               (Metal backend - see metal.md)
└── webgpu/              (WebGPU backend - see webgpu.md)
```

## Backend Implementations

The RHI has been successfully implemented for multiple graphics APIs, demonstrating its effectiveness as a true abstraction layer:

### Vulkan Backend ✅
- **Status**: Complete (Milestone 1.3)
- **Platforms**: Windows, Linux, macOS
- **Documentation**: [vulkan.md](vulkan.md)
- **Key Features**:
  - VMA (Vulkan Memory Allocator) integration
  - Explicit descriptor set management
  - Validation layer support
  - RenderDoc integration

### Metal Backend ✅
- **Status**: Complete (Milestone 4.1)
- **Platforms**: macOS, iOS-ready
- **Documentation**: [metal.md](metal.md)
- **Key Features**:
  - metal-cpp C++ bindings (no Objective-C)
  - SPIR-V to MSL shader transpilation
  - Automatic memory coherence
  - Xcode Metal Frame Debugger support

### WebGPU Backend ✅
- **Status**: Complete (Milestone 4.2)
- **Platforms**: Windows, Linux, macOS, Web (via Emscripten)
- **Documentation**: [webgpu.md](webgpu.md)
- **Key Features**:
  - Google's Dawn C++ implementation
  - SPIR-V to WGSL shader transpilation (SPIRV-Cross)
  - Bind group resource binding
  - Push constants emulated via small uniform buffer
  - Cubemap texture upload with per-face-per-mip writes
  - Platform surface bridges (Metal layer on macOS)

### Direct3D 12 Backend 🔄
- **Status**: Planned (Milestone 8.1 - Phase 8)
- **Platforms**: Windows
- **Key Challenges**: Root signatures, resource barriers, HLSL compilation
- **Note**: Postponed to Phase 8 to prioritize cross-platform WebGPU support

## Abstraction Effectiveness

The RHI successfully abstracts fundamental API differences:

| Concept | Vulkan | Metal | D3D12 | WebGPU |
|---------|--------|-------|-------|--------|
| **Device** | VkDevice | MTL::Device | ID3D12Device | GPUDevice |
| **Command Recording** | VkCommandBuffer | MTL::CommandBuffer + Encoders | ID3D12GraphicsCommandList | GPUCommandEncoder |
| **Resource Binding** | Descriptor Sets | Argument Buffers / Direct | Root Signatures | Bind Groups |
| **Shaders** | SPIR-V | MSL (transpiled) | DXIL/DXBC | WGSL |
| **Synchronization** | Fences + Semaphores | Semaphores | Fences | Promises |
| **Memory** | VMA | Resource Modes | Heaps | Automatic |

Despite these differences, **the same application code runs on all backends** without modification.

## Multi-Backend Benefits

Having multiple backend implementations provides:

1. **Validation**: Ensures RHI abstractions are truly API-agnostic
2. **Platform Coverage**: Native performance on all major platforms
3. **Flexibility**: Choose best API for target platform
4. **Debugging**: Cross-validate rendering bugs across backends
5. **Future-Proofing**: Easy to add new APIs (WebGPU, future graphics APIs)

---

**See Also**:
- [GPU Ray Tracing](ray_tracing.md) - Tracing rays in shaders
- [BVH and Ray Queries](bvh.md) - Ray tracing on the CPU
- [Modern Graphics APIs](modern_graphics_apis.md) - Underlying concepts
- [Vulkan Implementation](vulkan.md) - Vulkan-specific details
- [Metal Implementation](metal.md) - Metal-specific details
- [WebGPU Implementation](webgpu.md) - WebGPU-specific details