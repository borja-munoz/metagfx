// ============================================================================
// src/app/Application.h
// ============================================================================
#pragma once

#include "metagfx/core/Types.h"
#include "metagfx/rhi/GraphicsDevice.h"
#include "metagfx/rhi/Buffer.h"
#include "metagfx/rhi/Pipeline.h"
#include "metagfx/rhi/Types.h"
#include "metagfx/scene/Camera.h"
#include "metagfx/scene/Model.h"
#include "metagfx/scene/Scene.h"
#include "metagfx/renderer/RayTracingScene.h"
#include "metagfx/renderer/PathTracedView.h"
#include "metagfx/renderer/RayTracingMaterials.h"
#include "metagfx/renderer/RayTracingView.h"
#include "metagfx/scene/SceneBVH.h"
#include "metagfx/scene/PlanarMirror.h"
#include "metagfx/scene/ShadowMap.h"
#include <optional>
#include <SDL3/SDL.h>
#include <glm/glm.hpp>
#ifdef METAGFX_USE_VULKAN
#include <vulkan/vulkan.h>
#endif
#include <chrono>
#include <string>
#include <vector>
#include <array>
#include <functional>

namespace metagfx {

// Forward declarations
namespace rhi {
    class GraphicsDevice;
    class Buffer;
    class Pipeline;
    class Texture;
    class Sampler;
    class DescriptorSet;
}
class SkyLight;
class Material;
class DirectionalLight;
struct PbrtLoadResult;
struct PbrtCameraParams;

struct ApplicationConfig {
    std::string title = "MetaGFX";
    uint32 width = 1280;
    uint32 height = 720;
    bool vsync = true;
    rhi::GraphicsAPI graphicsAPI = rhi::GraphicsAPI::Vulkan;  // Default to Vulkan

    std::string scene;  // Shown first, empty for the default one
    enum class Shadows { Maps, Traced, Both } shadows = Shadows::Maps;
    int shadowRays = 4;  // Per light with a size, 0 = hard shadows
    rhi::RayTracingSupport rayTracing = rhi::RayTracingSupport::None;  // Path to use, None = the best one of the device
    std::optional<RayTracingViewMode> view;  // Ray-traced view to show instead of the usual image
    std::string screenshot;  // PNG to save before exiting, empty for the usual interactive mode
    bool exactGlass = false;  // See PathTracerSettings
    bool pathTraceOnCPU = false;  // Instead of the GPU, for a path-traced screenshot
    uint32 pathTracedSamples = 0;  // Per pixel, for a path-traced screenshot. 0 = the usual image. Can also be a PFM.
};

class Application {
public:
    Application(const ApplicationConfig& config);
    ~Application();

    void Run();

    // 0 unless the device cannot do what was asked for, or a screenshot could not be saved or caused validation errors
    int GetExitCode() const { return m_ExitCode; }
    void Shutdown();

private:
    void Init();
    void CreateTriangle();
    void CreateModelPipeline();
    enum class ModelPass {
        Color,            // Depth and color together
        DepthOnly,        // The first of two passes over the same meshes
        ColorAfterDepth,  // The second one, which only shades what is visible
    };
    Ref<rhi::Pipeline> MakeModelPipeline(const std::vector<uint8>& fragmentCode, const Ref<rhi::DescriptorSet>& layout,
                                         ModelPass pass);
    void CreateSkyboxPipeline();
    void CreateShadowPipeline();
    void CreateSkyboxCube();
    void CreateTestLights();
    void CreateGroundPlane();
    void CreateGroundPlaneDescriptorSets();
    void UpdateGroundPlanePosition();
    void LoadModel(const std::string& path);
    void LoadNextModel();
    void LoadPreviousModel();
    void UpdateModelDescriptorTextures(Material* material);
    void CreateMeshDescriptorSets();
    void ProcessEvents();
    void Update(float deltaTime);
    void Render();

    // ImGui
    void InitImGui();
    void ShutdownImGui();
    void RenderImGui(Ref<rhi::CommandBuffer> cmd, Ref<rhi::Texture> backBuffer);

    // Backend switching helpers
    void InitWindow(rhi::GraphicsAPI api);
    void InitGPUResources();
    void ShutdownGPUResources();
    void SwitchBackend(rhi::GraphicsAPI newAPI);

    ApplicationConfig m_Config;
    SDL_Window* m_Window = nullptr;
    bool m_Running = false;
    int m_ExitCode = 0;
    uint32 m_FrameNumber = 0;
    
    // Graphics resources
    Ref<rhi::GraphicsDevice> m_Device;
    Ref<rhi::Buffer> m_VertexBuffer;
    Ref<rhi::Pipeline> m_Pipeline;
    Ref<rhi::Pipeline> m_ModelPipeline;
    Ref<rhi::Pipeline> m_SkyboxPipeline;   // Pipeline for skybox rendering
    Ref<rhi::Pipeline> m_ShadowPipeline;   // Pipeline for shadow map rendering
    Ref<rhi::Pipeline> m_MirrorPipeline;   // Pipeline for the mirror surface quad
    Ref<rhi::Buffer> m_SkyboxVertexBuffer;  // Cube vertices for skybox
    Ref<rhi::Buffer> m_SkyboxIndexBuffer;   // Cube indices for skybox

    // Camera
    std::unique_ptr<Camera> m_Camera;
    bool m_FirstMouse = true;
    float m_LastX = 640.0f;
    float m_LastY = 360.0f;
    bool m_CameraEnabled = false;  // Disabled by default
    bool m_MouseButtonPressed = false;  // Track mouse button state for click-and-drag
    glm::vec2 m_MousePressPosition{ 0.0f };
    bool m_MouseDragged = false;  // Moved since the button was pressed: not a click
    
    // Uniform buffers
    struct UniformBufferObject {
        glm::mat4 model;
        glm::mat4 view;
        glm::mat4 projection;
    };

    // Settings for the model shader's PushConstants block (std140, 80 bytes)
    struct ModelPushConstants {
        glm::vec4 cameraPosition{ 0.0f, 0.0f, 0.0f, 1.0f };
        float splitX = 0.0f;  // In pixels. Shadows are traced to the right of it, and use shadow maps to the left
        float exposure = 1.0f;
        uint32 enableIBL = 0;
        float iblIntensity = 1.0f;
        uint32 shadowDebugMode = 0;
        uint32 enableShadows = 0;
        uint32 tracedLights = 0;  // One bit per light, only read with ray-traced shadows
        uint32 shadowRays = 0;  // The same. Per light, 0 = hard shadows
        glm::vec4 ambientLight{ 0.0f };  // rgb, used when IBL is off
        glm::vec4 clipPlane{ 0.0f };  // All zero = no clipping
    };
    static_assert(sizeof(ModelPushConstants) == 80, "Must match PushConstants in model.frag");
    
    Ref<rhi::Buffer> m_UniformBuffers[2];  // Double buffering for MVP
    Ref<rhi::Buffer> m_MaterialBuffers[2];  // Double buffering for material
    Ref<rhi::Buffer> m_GroundPlaneMaterialBuffer;  // Dedicated material buffer for ground plane
    Ref<rhi::Buffer> m_ShadowUniformBuffer[2];      // Shadow lookup in the model shader (per-frame)
    Ref<rhi::Buffer> m_ShadowPassUniformBuffer[2][ShadowMap::MAX_TILES];  // Depth pass light matrices [frame][tile]

    // Mirror buffers (per-frame). The reflection pass needs its own copies: buffers shared
    // with the main pass would only hold the last values written.
    Ref<rhi::Buffer> m_ReflectionUniformBuffers[2];      // Reflected camera
    Ref<rhi::Buffer> m_ReflectionPushConstantBuffer[2];  // Model shader settings + clip plane
    Ref<rhi::Buffer> m_MirrorTransformsBuffer[2];
    Ref<rhi::Buffer> m_MirrorParamsBuffer[2];

    // Push constant buffers (WebGPU requires these as uniform buffers)
    // Double-buffered to prevent race conditions: CPU writes frame N while GPU reads frame N-1
    Ref<rhi::Buffer> m_ModelPushConstantBuffer[2];  // Push constants for model shader (per-frame)
    Ref<rhi::Buffer> m_SkyboxPushConstantBuffer;    // Push constants for skybox shader
    Ref<rhi::DescriptorSet> m_DescriptorSet[2];  // Double-buffered (frame 0/1 use different uniform buffers)
    Ref<rhi::DescriptorSet> m_SkyboxDescriptorSet[2];  // Double-buffered for skybox
    Ref<rhi::DescriptorSet> m_ShadowDescriptorSet[2][ShadowMap::MAX_TILES];  // Shadow pass [frame][tile]
    Ref<rhi::DescriptorSet> m_GroundPlaneDescriptorSet[2];   // Double-buffered for ground plane
    Ref<rhi::DescriptorSet> m_MirrorDescriptorSet[2];        // Double-buffered for mirror surface

    // Per-mesh material support: each mesh gets its own material buffer and descriptor set pair.
    // This prevents the "last material wins" GPU race when a single shared buffer is overwritten
    // once per mesh during command recording but only read by the GPU after all writes are done.
    std::vector<Ref<rhi::Buffer>> m_MeshMaterialBuffers;         // One per mesh
    using MeshDescriptorSets = std::vector<std::array<Ref<rhi::DescriptorSet>, 2>>;  // [mesh][frame]
    MeshDescriptorSets m_MeshDescriptorSets;
    MeshDescriptorSets m_ReflectionMeshDescriptorSets;  // Reflection pass (created on first use)
    Ref<rhi::DescriptorSet> m_ReflectionSkyboxDescriptorSet[2];
    uint32 m_CurrentFrame = 0;

    // Drawing shared by the main and reflection passes
    static constexpr size_t NO_MESH = static_cast<size_t>(-1);
    ModelPushConstants MakeModelPushConstants() const;
    void BuildMeshDescriptorSets(MeshDescriptorSets& outSets,
                                 const Ref<rhi::Buffer> (&cameraBuffers)[2],
                                 const Ref<rhi::Buffer> (&pushConstantBuffers)[2]);
    void BuildSkyboxDescriptorSets(Ref<rhi::DescriptorSet> (&outSets)[2],
                                   const Ref<rhi::Buffer> (&cameraBuffers)[2]);
    void DrawModelMeshes(Ref<rhi::CommandBuffer> cmd, const MeshDescriptorSets& sets,
                         int instanceCount, size_t skipMesh, bool depthFirst);
    void DrawSkybox(Ref<rhi::CommandBuffer> cmd, const Ref<rhi::DescriptorSet>& descriptorSet);

    // PBRT scene environment (ApplicationEnvironment.cpp)
    void RestoreDefaultEnvironment();
    Ref<const SkyLight> GetPathTracerSky();
    void EnterPbrtView();
    void LeavePbrtView();
    void ApplyPbrtCamera(const PbrtCameraParams& camera);
    void RestoreCameraLens();
    void LoadPbrtEnvironment(const PbrtLoadResult& scene);

    // Screenshot for the image tests (ApplicationScreenshot.cpp)
    bool IsScreenshotFrame() const;  // Only at the start of a frame, which then sets m_IsScreenshotFrame
    bool m_IsScreenshotFrame = false;
    void PrepareScreenshot();
    void CopyScreenshot(rhi::CommandBuffer& cmd);
    void SaveScreenshot();
    void SavePathTracedImage();  // Instead of a screenshot
    std::vector<glm::vec3> RenderPathsOnGPU(const Camera& camera, const PathTracerSettings& settings,
                                            const std::function<void(float)>& progress);
    bool SaveHDRImage(const std::string& path, const std::vector<glm::vec3>& colors, uint32 width, uint32 height) const;
    Ref<rhi::Texture> m_ScreenshotTexture;
    Ref<rhi::Buffer> m_ScreenshotBuffer;

    // Shadows (ApplicationShadows.cpp)
    void DrawShadowSplit();
    int GetShadowRaysPerPixel() const;
    void CreateShadowBuffers();
    void ReleaseShadowResources();
    ShadowBounds GetShadowBounds() const;  // Around all instances
    void RenderShadowPass(Ref<rhi::CommandBuffer> cmd);
    DirectionalLight* GetMainDirectionalLight() const;
    struct TracedPipelines {
        Ref<rhi::Pipeline> depth;  // Drawn first, so that hidden surfaces trace no rays
        Ref<rhi::Pipeline> color;
    };
    void OnShadowSceneLoaded();
    void UpdateShadowMethod();
    bool UsesTracedShadows() const { return !m_TraceBindings.empty(); }
    const TracedPipelines& GetTracedPipelines() const;
    const Ref<rhi::Pipeline>& GetModelPipeline() const;
    void DrawShadowControls();

    // Ray queries (ApplicationRayQuery.cpp)
    struct PickedSurface {
        SceneRayHit hit;
        SurfacePoint surface;
        float distance = 0.0f;  // From the camera
        glm::vec3 albedo{ 0.0f }, emissive{ 0.0f };
        float roughness = 0.0f, metallic = 0.0f;
        uint32 textureFlags = 0;
        bool mirror = false;
    };
    std::vector<SceneBVH::MeshView> GetMeshViews() const;
    bool EnsureSceneBVH();
    bool HasHardwareRayTracing() const;
    std::unique_ptr<RayTracingScene> CreateHardwareScene() const;
    RayTracingScene* EnsureRayTracingScene();
    void ReleaseRayTracingScene();
    bool PrepareRayTracedView();
    std::vector<const Material*> GetMeshMaterials() const;
    bool EnsureRayTracingMaterials();
    bool CreateRayTracingView();
    bool CreatePathTracedView();
    bool ShowsPathTracedView() const { return m_RayTracingViewMode == RayTracingViewMode::PathTraced; }  // If any
    PathTracerLighting MakePathTracerLighting();
    bool EnsureRayTracingLights();
    void DrawPathTracerControls();
    RayTracingViewSettings MakeRayTracingViewSettings() const;
    void UpdateSceneBVHInstances();
    void ReleaseSceneBVH();
    void PickSurface(const glm::vec2& screen);
    void SaveNormalsImage();
    std::vector<Ray> GetViewRays() const;
    void CompareRayTracing();
    void DrawRayQueryControls();
    void DrawPickedSurface();

    // Planar mirrors (ApplicationMirror.cpp)
    struct ActiveMirror {
        bool active = false;
        bool fromScene = false;   // Scene mesh rather than the floor quad
        glm::vec4 plane{ 0.0f };  // Faces the camera
    };
    ActiveMirror ResolveActiveMirror() const;
    void CreateMirrorMesh();
    void CreateMirrorBuffers();
    void CreateMirrorDescriptorSets();
    void CreateMirrorPipeline();
    void UpdateMirrorPlacement();
    void EnsureMirrorResources();
    struct MirrorSurface {
        const Mesh* mesh;
        glm::mat4 mvp;            // Main camera
        glm::mat4 reflectionMVP;  // Lookup into the reflection texture
    };
    MirrorSurface GetMirrorSurface(const ActiveMirror& mirror, const UniformBufferObject& mainCamera) const;
    rhi::Rect2D GetReflectionArea(const MirrorSurface& surface) const;
    void DrawMainPass(Ref<rhi::CommandBuffer> cmd, const Ref<rhi::Texture>& target, const ActiveMirror& mirror,
                      const UniformBufferObject& camera, bool showRayTracedView);
    void RenderReflectionPass(Ref<rhi::CommandBuffer> cmd, const ActiveMirror& mirror,
                              const UniformBufferObject& mainCamera);
    void DrawMirrorSurface(Ref<rhi::CommandBuffer> cmd, const ActiveMirror& mirror,
                           const UniformBufferObject& mainCamera);
    void ReleaseMirrorResources();

    // Texture resources
    Ref<rhi::Sampler> m_LinearRepeatSampler;
    Ref<rhi::Texture> m_DefaultTexture;  // Checker pattern for albedo
    Ref<rhi::Texture> m_DefaultNormalMap;  // Flat normal map (128,128,255)
    Ref<rhi::Texture> m_DefaultWhiteTexture;  // White 1x1 for metallic/roughness/AO
    Ref<rhi::Texture> m_DefaultBlackTexture;  // Black 1x1 for emissive (no emission)
    Ref<rhi::Texture> m_DepthBuffer;  // Depth buffer for 3D rendering

    // IBL (Image-Based Lighting) resources
    Ref<rhi::Sampler> m_CubemapSampler;  // Linear filtering, clamped (cubemaps, BRDF LUT)
    Ref<rhi::Texture> m_IrradianceMap;   // Diffuse irradiance cubemap
    Ref<rhi::Texture> m_PrefilteredMap;  // Specular prefiltered cubemap
    Ref<rhi::Texture> m_BRDF_LUT;        // BRDF integration lookup table
    Ref<rhi::Texture> m_EnvironmentMap;  // Full-resolution environment map for skybox
    struct EnvironmentMaps {
        Ref<rhi::Texture> skybox, irradiance, prefiltered;
    };
    EnvironmentMaps m_DefaultEnvironment;  // Restored when leaving a PBRT scene with its own sky

    // Scene and model
    std::unique_ptr<Scene> m_Scene;
    std::unique_ptr<Model> m_Model;
    std::unique_ptr<Model> m_GroundPlane;  // Ground plane to visualize shadows
    std::unique_ptr<Mesh> m_MirrorMesh;    // Unit quad for the floor mirror

    // Shadow mapping
    std::unique_ptr<ShadowMap> m_ShadowMap;
    bool m_EnableShadows = true;
    float m_ShadowBias = 0.002f;  // Fraction of the shadow bounds radius
    ShadowBounds m_ShadowBounds;
    int m_ShadowDebugMode = 0;  // 0 = off, 1 = shadow factor, 2 = normals, 3 = tile coordinates
    int m_ShadowDebugTile = -1;  // Atlas tile shown by the debug modes, -1 = all
    int m_ShadowDebugLight = -1;  // The same for ray-traced shadows, -1 = all

    // Ray-traced shadows. The model shader then has another version, with the scene in its descriptor sets.
    bool m_TraceShadows = false;  // Method selected in the UI
    std::string m_TraceShadowsStatus;
    std::vector<rhi::DescriptorBindingDesc> m_TraceBindings;  // In the current descriptor sets, empty with shadow maps
    bool m_TraceBindingsChanged = false;
    TracedPipelines m_TracedPipelines[2];  // [uses hardware], created on first use
    bool m_ShadowsUseHardware = false;
    bool m_SplitShadows = false;  // Shadow maps on the left, traced on the right
    float m_SplitPosition = 0.5f;  // Relative to the width of the window
    int m_ShadowRays = 4;  // Per light with a size, 0 = hard shadows

    bool m_ShowGroundPlane = true;  // Show/hide ground plane
    struct ViewSettings {
        bool groundPlane, skybox;
    };
    std::optional<ViewSettings> m_ViewBeforePbrt;  // Set while a PBRT scene is loaded
    struct CameraLens {
        float fov, nearPlane, farPlane;
    };
    std::optional<CameraLens> m_LensBeforePbrt;  // Set while a PBRT scene's own camera is in use
    glm::vec3 m_LightDirection{ 0.0f };       // UI value for the first directional light
    glm::vec3 m_SceneLightDirection{ 0.0f };  // Its direction when the scene was loaded

    // Planar mirror reflections
    Ref<rhi::Texture> m_ReflectionColorTexture;  // Swap chain format and size
    Ref<rhi::Texture> m_ReflectionDepthTexture;
    PlanarMirror m_SceneMirror;           // Flat mirror mesh in the loaded scene, if any
    bool  m_EnableSceneMirror  = true;
    bool  m_EnableMirror       = false;   // Floor mirror (replaces the ground plane)
    float m_MirrorY            = 0.0f;    // Floor mirror height, reset for each model
    float m_MirrorSize         = 10.0f;   // Floor mirror half-extent, reset for each model
    float m_MirrorReflectivity = 0.85f;

    // Ray queries
    std::unique_ptr<SceneBVH> m_SceneBVH;  // Built on first use, dropped with the model
    BVHStats m_SceneBVHStats;
    float m_SceneBVHBuildMs = 0.0f;
    std::optional<PickedSurface> m_PickedSurface;
    std::string m_NormalsImageStatus;
    std::unique_ptr<RayTracingScene> m_RayTracingScene;  // On the GPU, for the selected path. Built on first use.
    bool m_UseHardwareRayTracing = true;                 // Where the device supports it
    float m_RayTracingBuildMs = 0.0f;
    std::string m_RayTracingStatus;
    bool m_RayTracingPathChanged = false;
    // These belong to m_RayTracingScene, and exist once their view was shown
    std::unique_ptr<RayTracingMaterials> m_RayTracingMaterials;
    std::unique_ptr<RayTracingView> m_RayTracingView;
    std::unique_ptr<PathTracedView> m_PathTracedView;
    PathTracerSettings m_PathTracedViewSettings{ .samples = 0 };  // No limit
    bool m_ShowRayTracedView = false;
    RayTracingViewMode m_RayTracingViewMode = RayTracingViewMode::Colors;
    std::string m_PendingPathTracedImage;  // File to save the view to, also at the start of the next frame
    bool m_CompareRayTracing = false;  // At the start of the next frame, since it waits for the GPU

    // Model management
    struct ModelEntry {
        std::string name;  // In the UI
        std::string path;
    };
    std::vector<ModelEntry> m_AvailableModels;  // Sorted by name
    int m_CurrentModelIndex = 0;
    std::string m_PendingModelPath;  // Model to load at start of next frame
    bool m_HasPendingModel = false;

    // Deferred deletion queue for old models
    struct PendingDeletion {
        std::unique_ptr<Model> model;
        uint32 frameCount;  // Frames to wait before deletion
    };
    std::vector<PendingDeletion> m_DeletionQueue;

    // ImGui state (Vulkan-specific; Metal and WebGPU use different mechanisms)
#ifdef METAGFX_USE_VULKAN
    VkDescriptorPool m_ImGuiDescriptorPool = VK_NULL_HANDLE;
    VkRenderPass m_ImGuiRenderPass = VK_NULL_HANDLE;
    std::vector<VkFramebuffer> m_ImGuiFramebuffers;  // One per swap chain image
#endif

    // Pending backend switch (deferred to start of next frame to avoid mid-render teardown)
    bool m_HasPendingBackendSwitch = false;
    rhi::GraphicsAPI m_PendingBackendAPI = rhi::GraphicsAPI::Vulkan;

    // ── Feature 1: Frustum culling ──────────────────────────────────────────
    bool m_EnableFrustumCulling = true;

    // ── Feature 2: LOD ──────────────────────────────────────────────────────
    bool  m_EnableLOD      = true;
    float m_LOD1Distance   = 5.0f;
    float m_LOD2Distance   = 20.0f;

    // ── Feature 3: Instanced rendering ─────────────────────────────────────
    bool              m_EnableInstancing = false;
    int               m_InstanceGridSize = 3;     // N×N grid
    float             m_InstanceSpacing  = 2.0f;
    Ref<rhi::Buffer>         m_InstanceBuffer;            // N×N mat4 transforms (sized for max instances)
    Ref<rhi::Buffer>         m_ShadowInstanceBuffer;      // All transforms: m_InstanceBuffer only holds what the camera sees
    Ref<rhi::Buffer>         m_SingleInstanceBuffer;      // 1 identity mat4 — always bound to slot 1 for non-instanced draws
    bool                     m_InstanceBufferDirty = false;  // Recreate at start of next frame (not mid-frame)
    std::vector<glm::mat4>   m_InstanceTransforms;        // CPU-side full set of instance transforms

    void CreateInstanceBuffer();  // Create / recreate the instance buffer
    void RecreateSkyboxDescriptorSets();  // Rebuild skybox desc sets after m_EnvironmentMap changes

    // ── Feature 4: Performance metrics ─────────────────────────────────────
    struct FrameMetrics {
        uint32 drawCalls     = 0;
        uint32 triangles     = 0;
        uint32 culledMeshes  = 0;
        float  frameTimeMs   = 0.0f;
    };
    FrameMetrics m_Metrics{};
    std::chrono::steady_clock::time_point m_FrameStart;

    // Smoothed display values — updated every 500 ms to avoid flickering
    float  m_DisplayFrameTimeMs = 0.0f;
    float  m_DisplayFps         = 0.0f;
    float  m_DisplayAccumMs     = 0.0f;
    int    m_DisplayFrameCount  = 0;

    // GUI parameters
    float m_Exposure = 1.0f;
    bool m_EnableIBL = false;  // Disable IBL by default for shadow visualization
    bool m_HasDefaultLights = true;  // The scene brings none of its own
    Ref<const SkyLight> m_SkyLight;  // The PBRT scene's sky for the path tracer
    Ref<const SkyLight> m_DefaultSkyLight;  // Made from the default skybox when it is first needed
    bool m_DefaultSkyFailed = false;
    bool m_UseDefaultSky = true;  // In the path tracer, instead of the default lights
    glm::vec3 m_SkyColor{ 0.0f };  // Average color of the PBRT scene's sky
    bool m_HasSkyAmbient = false;  // Use it as ambient light instead of the default 3%
    float m_SkyAmbientStrength = 0.5f;  // Walls block part of the sky indoors
    float m_IBLIntensity = 0.5f;  // Same default as the sky ambient, so toggling IBL keeps the brightness
    bool m_ShowSkybox = false;  // Hide skybox by default for shadow visualization
    float m_SkyboxLOD = 0.0f;  // Skybox mipmap LOD (0 = sharp, higher = blurred)
    bool m_ShowDemoWindow = false;
};

} // namespace metagfx