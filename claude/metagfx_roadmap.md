# Implementation Plan: MetaGFX - A backend-agnostic physically-based renderer

## Core Technology Stack

- **Language**: C++20
- **Build System**: CMake 3.20+
- **Window Management**: SDL3 (supports Vulkan, D3D12, Metal)
- **Mathematics**: GLM or custom library
- **Model Loading**: Assimp, tinyobjloader
- **PBRT Parsing**: Custom implementation

## General Architecture

```
┌─────────────────────────────────────────────────────────────────┐
│                     Application Layer                           │
├─────────────────────────────────────────────────────────────────┤
│                   Rendering Modes (Switchable)                  │
│   ┌─────────────┬──────────────────┬────────────────────────┐   │
│   │Rasterization│  Hybrid Renderer │  Path Tracing          │   │
│   │- Shadow Maps│  - Raster + RT   │  - Full Ray Tracing    │   │
│   │- Forward    │  - RT Shadows    │  - Global Illumination │   │
│   │- PBR + IBL  │  - RT Reflections│  - Unbiased            │   │
│   └─────────────┴──────────────────┴────────────────────────┘   │
├─────────────────────────────────────────────────────────────────┤
│                Renderer Core (Shared)                           │
│        (Scene, Camera, Materials, Lights, BVH)                  │
├─────────────────────────────────────────────────────────────────┤
│            Graphics Abstraction Layer (RHI)                     │
│   - Rasterization Pipeline    - Ray Tracing Pipeline            │
│   - Compute Shaders           - Acceleration Structures         │
├─────────────┬───────────┬────────────┬──────────────────────────┤
│   Vulkan    │   D3D12   │    Metal   │   WebGPU                 │
└─────────────┴───────────┴────────────┴──────────────────────────┘
```

### Rendering Modes Philosophy

MetaGFX implements a **modular rendering architecture** with three distinct modes:

1. **Rasterization Mode** (Phase 3)
   - Traditional forward rendering with PBR shading
   - Shadow mapping for directional/point/spot lights
   - Image-based lighting (IBL)
   - Fast, real-time performance
   - Works on all hardware

2. **Hybrid Mode** (Phase 6)
   - Rasterization for primary visibility
   - Ray tracing for selective effects (shadows, reflections, AO)
   - Best quality-to-performance ratio
   - Uses RT hardware where available, and compute shaders elsewhere

3. **Path Tracing Mode** (Phase 7)
   - Full ray tracing for all light transport
   - Physically accurate global illumination
   - Progressive refinement for offline/high-quality renders
   - Supports interactive and production rendering

**Key Design Principles**:
- **Shared Scene Representation**: All modes use the same scene graph, materials, and lights
- **Runtime Switching**: User can toggle between modes without reloading assets
- **Graceful Degradation**: Hybrid mode falls back to rasterization if RT unavailable
- **Incremental Implementation**: Each mode builds on the previous foundation

---

## PHASE 1: Fundamentals and Base Architecture

### Milestone 1.1: Project Setup
**Goal**: Working basic project structure

- Configure CMake with modular organization
- Integrate SDL3 for window management
- Set up platform-specific build options (Windows/Linux/macOS)
- Directory structure:
  ```
  /src
    /core          - Base classes, math
    /rhi           - Graphics API abstraction
    /scene         - Scene management
    /renderer      - Rendering logic
  /include
  /external        - Third-party dependencies
  /assets          - Models, textures, scenes
  ```
- Basic logging system

**Deliverable**: Project that compiles and opens an empty window

---

### Milestone 1.2: Graphics API Abstraction (RHI) - Basic Concepts
**Goal**: Abstraction layer for basic commands

Define abstract interfaces for:
- `GraphicsDevice`: graphics device initialization
- `SwapChain`: presentation chain
- `CommandBuffer`: command recording
- `Buffer`: GPU buffers (vertex, index, uniform)
- `Pipeline`: graphics pipeline states
- `Shader`: shader compilation and management

**Deliverable**: Documented C++ abstract interfaces

---

### Milestone 1.3: Vulkan Implementation - "Hello Triangle"
**Goal**: First functional renderer with Vulkan

- Implement RHI for Vulkan
- Create instance, device, swap chain
- Basic graphics pipeline (vertex + fragment shader)
- Render a triangle with vertex colors
- Basic render loop

**Deliverable**: Color triangle rendered with Vulkan

---

### Milestone 1.4: Camera and Transformation System
**Goal**: Viewport and projection control

- Camera class (perspective and orthographic)
- View and projection matrices
- Camera controls (orbit, first person)
- Uniform buffers for MVP matrices

**Deliverable**: Triangle that can be viewed from different angles

---

## PHASE 2: Geometry and Basic Assets

### Milestone 2.1: Simple Mesh Loading
**Goal**: Render geometry from files

- Integrate tinyobjloader or Assimp
- Load basic OBJ/glTF files
- Vertex buffer and index buffer management
- Render cubes, spheres, simple models

**Deliverable**: Basic 3D models loaded from files

---

### Milestone 2.2: Basic Material System
**Goal**: Surface visual properties

- Material class with basic properties (color, roughness, metallic)
- Shader with simple lighting model (Phong/Blinn-Phong)
- Uniform buffers for material properties

**Deliverable**: Objects with different materials

---

### Milestone 2.3: Textures and Samplers
**Goal**: Texture mapping

- Image loading (stb_image)
- Texture abstraction in RHI
- UV coordinates
- Texture samplers (filtering, wrapping)
- Albedo maps in materials

**Deliverable**: Models with applied textures

---

## PHASE 3: Lighting and PBR Shading

### Milestone 3.1: Light System
**Goal**: Different types of light sources

- Light base class
- Point lights
- Directional lights
- Spot lights
- Light buffer on GPU
- Forward rendering with multiple lights

**Deliverable**: Scene with various light types

---

### Milestone 3.2: PBR - Physically Based Rendering
**Goal**: Realistic shading model

- Implement Cook-Torrance BRDF
- Roughness and metallic maps
- Normal mapping
- Basic Image-Based Lighting (IBL)
- Environment with skybox/environment map

**Deliverable**: Realistic PBR materials

---

### Milestone 3.3: Shadow Mapping (Rasterization Mode)
**Goal**: Cast shadows using traditional shadow mapping

- **Rendering Mode Foundation**: Establish modular renderer architecture
  - Abstract `Renderer` base class with mode-specific implementations
  - `RasterizationRenderer`: Forward rendering with shadow maps
  - Runtime mode switching infrastructure

- **Shadow Mapping Implementation**:
  - Shadow map framebuffer and depth texture
  - Shadow pass: render scene from light's perspective
  - PCF (Percentage Closer Filtering) for soft shadows
  - Shadow bias to prevent shadow acne
  - Support for directional lights (primary focus)
  - Point light shadows with cubemap depth textures (stretch goal)

- **Shader Integration**:
  - Light-space transformation matrices
  - Shadow coordinate calculation in vertex shader
  - PCF sampling in fragment shader
  - Configurable shadow map resolution

- **Quality Settings**:
  - Shadow map resolution presets (512, 1024, 2048, 4096)
  - PCF kernel size options (3x3, 5x5, 7x7)
  - Shadow distance/fade for performance

**Deliverable**: Scene with dynamic rasterized shadows from directional lights

**Note**: This implements the **Rasterization Mode** shadow system. Future milestones will add:
- **Milestone 6.3** (Hybrid Mode): Ray-traced shadows for every light, with soft edges
- **Milestone 6.4** (Hybrid Mode): Hardware ray tracing on Vulkan, with ray queries
- **Milestone 7.1** (Path Tracing Mode): Physically accurate soft shadows via path tracing

---

## PHASE 4: Multi-API and Optimizations

### Milestone 4.1: Metal Implementation
**Goal**: macOS/iOS support

- Implement RHI for Metal
- Platform-specific adaptations
- Verify that entire renderer core works unchanged
- API selection system at compile/runtime

**Deliverable**: Renderer working with Metal on macOS

---

### Milestone 4.2: WebGPU Implementation
**Goal**: Web and portability support

- Implement RHI for WebGPU (dawn or wgpu)
- API limitation considerations

**Deliverable**: Renderer working with WebGPU

---

### Milestone 4.3: Rendering Optimizations
**Goal**: Improve performance

- Frustum culling
- Backface culling
- Basic Level of Detail (LOD)
- Instanced rendering
- Profiling and performance metrics

**Deliverable**: Complex scenes at stable framerates

---

## PHASE 5: PBRT Scene Parser

### Milestone 5.1: Basic PBRT Parser
**Goal**: Read PBRT v3/v4 scene files

- Lexer and parser for PBRT syntax
- Load geometry (shapes)
- Load basic materials
- Load transformations
- Load camera and film

**Deliverable**: Simple PBRT scenes rendered

---

### Milestone 5.2: Advanced PBRT Features
**Goal**: Complete format support

- All shape types
- All materials (glass, metal, plastic, etc.)
- Textures and maps
- Instancing
- Area lights

**Deliverable**: Complex PBRT scenes working

---

### Milestone 5.3: Multi-Light Shadows, Mirrors, Subdivision
**Goal**: Close the main visual gaps in rasterized PBRT scenes

- **Foundations**: consistent shadow map orientation across APIs, offscreen and depth-only render passes on Vulkan
- **Loop subdivision**: PBRT `loopsubdiv` shape
- **Planar mirror**: offscreen reflection pass, for flat mirrors in PBRT scenes and an optional floor mirror
- **Multi-light shadows**: up to 4 directional and spot lights

**Deliverable**: Matching shadows and reflections on Vulkan, Metal and WebGPU

See `claude/milestone_5_3/implementation_plan.md` for the detailed plan.

---

## PHASE 6: Hardware Ray Tracing and Hybrid Rendering

### Milestone 6.1: BVH (Bounding Volume Hierarchy)
**Goal**: Ray query acceleration structures

- **CPU BVH Implementation**:
  - AABB (Axis-Aligned Bounding Box) primitive
  - BVH construction (SAH - Surface Area Heuristic)
  - BVH traversal on CPU
  - Basic ray-AABB and ray-triangle intersection tests

- **RHI Abstraction for Acceleration Structures**:
  - Abstract interfaces for BLAS (Bottom-Level AS) and TLAS (Top-Level AS)
  - Geometry descriptor structures
  - Instance descriptor structures
  - Build and update operations

**Deliverable**: Functional CPU BVH + Abstract AS interfaces in RHI

See `claude/milestone_6_1/implementation_plan.md` for the detailed plan.

---

### Milestone 6.2: GPU Ray Tracing
**Goal**: Trace rays on the GPU on every backend

- **RHI Compute Support**:
  - Compute pipelines and `CommandBuffer::Dispatch()`
  - Writable storage buffers (storage textures when a shader needs them)

- **Compute Path** (Vulkan, WebGPU, and any device without hardware support):
  - Upload the CPU BVH from Milestone 6.1 to storage buffers
  - Two-level traversal and triangle intersection in compute shaders

- **Hardware Path** (Metal):
  - Bottom- and top-level acceleration structures built by the driver from the same meshes and instances
  - `CommandBuffer::BuildAccelerationStructure()`

- **Common Interface**:
  - The application queries which path the device offers
  - The same ray queries and results on both paths, checked against the CPU BVH

- **Debug View**: normals, distance, meshes and instances, traced every frame. Without materials, so it cannot show the scene's colors

**Deliverable**: The same rays give matching hits on Vulkan, Metal and WebGPU

See `claude/milestone_6_2/implementation_plan.md` for the detailed plan.

**Later**: the Vulkan ray tracing extensions (VK_KHR_acceleration_structure, VK_KHR_ray_query). MoltenVK does not support them, and no other ray tracing hardware is available for testing.

**Note**: D3D12/DXR ray tracing support is implemented in Phase 8 (Milestone 8.2)

---

### Milestone 6.3: Ray-Traced Shadows
**Goal**: Shadows from every light, traced with rays

- **Automated Tests**:
  - Build and tests on GitHub Actions: Linux (Vulkan on Lavapipe), macOS and Windows
  - Graphics device without a window
- **Ray-Traced Shadows**:
  - Shadow rays from the existing forward shader, without a G-buffer
  - All lights, point and area lights included
  - Glass and glowing meshes do not block light
  - Soft shadows from the size of the light
- **Comparison**: side by side with shadow maps

**Deliverable**: Choice between shadow maps and ray-traced shadows on every backend

See `claude/milestone_6_3/implementation_plan.md` for the detailed plan, and `claude/roadmap_review.md` for the reasons behind this and the following milestones.

---

### Milestone 6.4: Vulkan Ray Queries
**Goal**: The hardware path of Milestone 6.2 on Vulkan

- VK_KHR_acceleration_structure and VK_KHR_ray_query, behind the existing RHI interfaces
- `--ray-tracing compute|hardware` to choose the path
- Tested on Lavapipe, and by hand on an NVIDIA T4 on Google Colab. MoltenVK has no ray queries yet

**Deliverable**: The same hits as the CPU BVH through Vulkan ray queries

See `claude/milestone_6_4/implementation_plan.md` for the detailed plan.

---

## PHASE 7: Path Tracing Mode

### Milestone 7.1: Materials for Ray Tracing
**Goal**: Shaders can shade what a ray hits

- Material parameters, textures and lights available from any hit, on every backend
- Textures packed into texture arrays, since WebGPU has no open-ended texture lists
- Ray-traced view with the scene's real colors

**Deliverable**: Ray-traced view that matches the colors of the rasterizer

See `claude/milestone_7_1/implementation_plan.md` for the detailed plan.

**Optional afterwards**: alpha-tested surfaces for rays (leaves and fences are solid today), ray-traced reflections and ambient occlusion

---

### Milestone 7.2: CPU Path Tracer
**Goal**: Correct global illumination, as the reference for the GPU

- Small and correct rather than fast, on all CPU cores
- BSDF sampling, Russian roulette, emissive meshes as lights
- Light sampling and multiple importance sampling from the start
- Material and sampling code shared with the GPU version if possible (GLSL that also compiles as C++ with GLM)
- HDR accumulation, saved as an image from the command line

**Deliverable**: The Cornell box matches its HDR reference, made with Tungsten

See `claude/milestone_7_2/implementation_plan.md` for the detailed plan.

---

### Milestone 7.3: GPU Path Tracer
**Goal**: Interactive path tracing

- Same algorithm in compute shaders, on both ray tracing paths
- HDR accumulation that restarts when the camera or the scene changes: it sharpens while the camera is still
- High-quality stills: any number of samples, one per pixel and frame, saved as an image, also from the command line
- Tone mapping in a separate pass
- Checked against the CPU version

**Deliverable**: Interactive path tracer that converges to the CPU image

See `claude/milestone_7_3/implementation_plan.md` for the detailed plan.

---

### Milestone 7.4: Noise Reduction
**Goal**: Clean images with fewer samples

- Stratified and low-discrepancy sampling (Halton, Sobol)
- Adaptive sampling
- Denoising with normals and albedo (Intel Open Image Denoise)

**Deliverable**: Less noise with the same number of samples

---

### Milestone 7.5: Real-Time Ray Tracing
**Goal**: Smooth ray-traced images at 60 fps while the camera moves

Ray-traced shadows in the bathroom take 29 ms per frame with 1 ray per light and 92 ms with 4 (Apple M3, 1280x720, hardware path).

- Reuse of earlier frames, for shadows first and then for the path tracer. Only the camera moves, so the depth and the previous camera tell where each point was
- Accumulation from 7.3 takes over when the camera stops
- Filter guided by depth and normals
- One or two shadow rays per pixel for all lights together, towards lights chosen at random. ReSTIR optional
- Lower resolution with upscaling, on every backend, only if the rest is not enough

**Deliverable**: The bathroom with smooth ray-traced shadows in 16 ms per frame on an Apple M3

---

### Milestone 7.6: Tone Curves
**Goal**: Bright areas that fade to white instead of being cut off

Today every view multiplies by the exposure, clamps at 1 and applies gamma. Windows, lamps and skies lose their color and detail.

- A choice of curves, for every view and for stills: clamp (as today), and film-like ones such as AgX, ACES and Khronos PBR Neutral
- The rasterizer draws to an HDR image first, so that it can use the tone mapping pass from 7.3. This also allows glow around bright areas (bloom) later
- Automatic exposure, optional
- Clamp stays in the image tests and in comparisons between renderers

**Deliverable**: The bathroom and the classroom without white, cut-off areas, in every view

---

## PHASE 8: Direct3D 12 Backend

### Milestone 8.1: Direct3D 12 Implementation
**Goal**: Windows graphics backend

- Implement RHI for D3D12
- Verify that entire renderer core works unchanged
- D3D12 memory management (D3D12MA)
- Resource state tracking and barriers

**Testing**: WARP on GitHub Actions. To be tried on a real Windows machine before it is complete

**Deliverable**: Renderer working with D3D12 on Windows

---

### Milestone 8.2: DXR Ray Tracing Support
**Goal**: DirectX Raytracing integration

- DXR acceleration structures (BLAS/TLAS)
- Ray queries (DXR 1.1), which fit the shader functions of Milestone 6.2, instead of ray tracing pipelines
- Integration with ray-traced shadows and path tracing

**Deliverable**: Ray tracing support on D3D12/DXR

---

## PHASE 9: Advanced Techniques

### Milestone 9.1: Photon Mapping
**Goal**: Two-pass algorithm for caustics

- Photon emission from lights
- Photon tracing and storage
- Kd-tree structure for photon map
- Radiance estimation
- Caustics and color bleeding

**Deliverable**: Visible caustic effects

---

### Milestone 9.2: Bidirectional Path Tracing
**Goal**: Improve convergence in difficult scenes

- Light paths and eye paths
- Path connection
- MIS for combining strategies

**Deliverable**: Better quality in complex indirect lighting scenes

---

### Milestone 9.3: Volumetric Rendering
**Goal**: Participating media

- Scattering and absorption
- Transmittance
- Volume ray marching
- Fog, smoke, basic subsurface scattering

**Deliverable**: Volumetric effects

---

## PHASE 10: Production Features

### Milestone 10.1: Complete Asset System
**Goal**: Robust content pipeline

- Centralized asset manager
- Texture streaming
- Compression (BC7, ASTC, ETC2)
- Automatic mipmapping
- Asset cache

**Deliverable**: Efficient resource management

---

### Milestone 10.2: Offline Rendering System
**Goal**: High-quality rendering

- Progressive rendering
- Checkpoint saving
- Output to HDR formats (EXR)
- Tone mapping
- Basic post-processing

**Deliverable**: Offline rendering tool

---

### Milestone 10.3: Interactive Editor/Viewer
**Goal**: Interface for working with scenes

- UI with ImGui
- Scene manipulation
- Material editor
- Real-time preview
- Scene load/save
- One acceleration structure per mesh, so that moving an object does not build the whole model again

**Deliverable**: Complete application with GUI

---

## PHASE 11: Final Optimization and Polish

### Milestone 11.1: Profiling and Optimization
- GPU profiling (NSight, RenderDoc, PIX)
- CPU profiling
- Memory profiling
- Compaction of acceleration structures, for large scenes
- Hot path optimization
- Parallelization (threading)

---

### Milestone 11.2: Testing and Validation
- More unit and image tests (started in Milestone 6.3)
- Validation against reference renders (PBRT)
- Benchmark suite

---

### Milestone 11.3: Documentation
- Architecture documentation
- API reference
- User guide
- Examples and tutorials

---

## Dependencies

### Required
- SDL3: window and input management
- GLM: mathematics
- stb_image: image loading
- Assimp: OBJ loading
- imgui: user interface components

### Per API
- **Vulkan**: Vulkan SDK, volk (loader)
- **D3D12**: Windows SDK, D3D12MA (memory allocator)
- **Metal**: Xcode, Metal SDK
- **WebGPU**: dawn or wgpu-native

### Optional
- Catch2: testing
- Intel OIDN: denoising

---

## Important Considerations

1. **Multi-API Debugging**: Implement exhaustive validation in RHI layer
2. **Shaders**: Use SPIRV-Cross for transpilation or maintain native versions
3. **Continuous Testing**: Validate each new feature across all APIs
4. **GPU Synchronization**: Different models between APIs (fences, semaphores)
5. **Memory**: API-specific memory managers (VMA, D3D12MA)
6. **Performance**: Don't optimize prematurely, functionality first
7. **Modular Rendering**: Design renderer abstraction to support mode switching without scene reload

---

## Rendering Mode Comparison

| Feature | Rasterization | Hybrid | Path Tracing |
|---------|---------------|--------|--------------|
| **Primary Visibility** | Rasterization | Rasterization | Ray Tracing |
| **Shadows** | Shadow Maps | RT Shadows | Path Traced |
| **Reflections** | Screen-space/IBL | RT Reflections (optional) | Path Traced |
| **Global Illumination** | IBL Approximation | IBL + RT AO (optional) | Full GI |
| **Transparency** | Alpha blending | Alpha + RT refraction | Path Traced |
| **Performance** | 60-144 FPS | 30-60 FPS | 1-30 FPS (progressive) |
| **Hardware Requirements** | Any GPU | Any GPU, faster with RT hardware | Any GPU, faster with RT hardware |
| **Use Cases** | Real-time games | High-quality real-time | Offline/production renders |
| **Implementation Phase** | Phase 3 | Phase 6 | Phase 7 |

### When to Use Each Mode

**Rasterization Mode**:
- Interactive scene exploration and editing
- Target platforms without RT hardware
- Games and real-time applications
- Maximum performance required

**Hybrid Mode**:
- High-quality real-time rendering on RT hardware
- Architectural visualization
- Product visualization with accurate shadows/reflections
- Best quality-to-performance balance

**Path Tracing Mode**:
- Offline rendering for film/animation
- Product marketing renders
- Photorealistic visualization
- Reference images for comparison
- When physical accuracy is required

### Shared Implementation Benefits

All three modes share:
- Scene graph and asset management
- Material system (PBR properties)
- Light definitions
- Camera system
- BVH acceleration structure (CPU for culling, GPU for RT)

This means:
- **No asset duplication**: Same models, textures, materials work in all modes
- **Easy comparison**: Switch modes with a single button press
- **Incremental development**: Each mode builds on previous foundations
- **Fallback support**: Graceful degradation when RT hardware unavailable

---

## Phase Summary

### Phase 1-2: Foundation (Milestones 1.1-2.3) ✅ COMPLETED
- Project setup, RHI abstraction, Vulkan backend
- Camera system, mesh loading, materials, textures
- **Current Status**: All milestones complete

### Phase 3: Rasterization Mode (Milestones 3.1-3.3) ✅ COMPLETED
- Light system (point, directional, spot)
- PBR rendering with Cook-Torrance BRDF
- **Shadow mapping** with PCF filtering
- **Deliverable**: Full rasterization renderer (60-144 FPS)

### Phase 4: Multi-API Support (Milestones 4.1-4.3) ✅ COMPLETED
- Metal, WebGPU backends
- Rendering optimizations (culling, LOD, instancing)
- Cross-platform validation

### Phase 5: PBRT Parser (Milestones 5.1-5.3) ✅ COMPLETED
- Scene file format support
- Advanced material and geometry types
- Multi-light shadows, planar mirrors, Loop subdivision
- Production-ready asset pipeline
- **Current Status**: All milestones complete

### Phase 6: Hybrid Mode (Milestones 6.1-6.4)
- CPU BVH and GPU acceleration structures
- Ray queries on hardware (Metal, Vulkan) and in compute shaders
- Automated tests, **ray-traced shadows**
- **Deliverable**: Hybrid rasterization + RT (30-60 FPS)
- **Current Status**: Complete

### Phase 7: Path Tracing Mode (Milestones 7.1-7.6)
- Materials for ray tracing
- CPU path tracer as the reference, then **GPU path tracing**
- Better sampling and denoising
- Real-time ray tracing at 60 fps
- Film-like tone curves
- **Deliverable**: Full path tracer (1-30 FPS progressive)
- **Current Status**: Milestones 7.1 and 7.2 complete

### Phase 8: Direct3D 12 Backend (Milestones 8.1-8.2)
- D3D12 rasterization backend
- DXR ray tracing support
- Windows platform support

### Phase 9-11: Advanced Features
- Photon mapping, bidirectional path tracing, volumetric rendering
- Production pipeline (asset management, offline rendering, editor)
- Final optimization and documentation

**Current Focus**: Milestone 7.3 - GPU Path Tracer