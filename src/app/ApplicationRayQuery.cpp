// ============================================================================
// src/app/ApplicationRayQuery.cpp
//
// Ray queries against the loaded model: click to pick a surface, an image of the surface
// normals to compare with the rasterized ones, a comparison of the GPU with the CPU, and a view
// that is ray traced on the GPU every frame.
// ============================================================================
#include "Application.h"
#include "metagfx/core/Logger.h"
#include "metagfx/renderer/RayTracingCheck.h"
#include "metagfx/rhi/GraphicsDevice.h"
#include "metagfx/rhi/SwapChain.h"
#include "metagfx/scene/Material.h"
#include "metagfx/scene/Mesh.h"
#include "metagfx/scene/Model.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <imgui.h>
#include <system_error>
#include <thread>

namespace metagfx {

namespace {

constexpr const char* NORMALS_IMAGE = "raycast_normals.bmp";

float MillisecondsSince(std::chrono::steady_clock::time_point start) {
    return std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - start).count();
}

} // namespace

// Full detail (LOD 0), in the order of the model's meshes. Those that are not drawn are left empty.
std::vector<SceneBVH::MeshView> Application::GetMeshViews() const {
    static const std::vector<Vertex> NO_VERTICES;
    static const std::vector<uint32> NO_INDICES;

    std::vector<SceneBVH::MeshView> views;
    if (!m_Model) return views;
    views.reserve(m_Model->GetMeshes().size());
    for (const auto& mesh : m_Model->GetMeshes()) {
        if (mesh && mesh->IsValid() && mesh->GetMaterial()) {
            views.push_back({ mesh->GetVertices(), mesh->GetIndices(), mesh->GetMaterial()->BlocksLight() });
        } else {
            views.push_back({ NO_VERTICES, NO_INDICES });
        }
    }
    return views;
}

// Returns whether there is anything to trace
bool Application::EnsureSceneBVH() {
    if (!m_Model || !m_Model->IsValid()) return false;
    if (!m_SceneBVH) {
        const auto start = std::chrono::steady_clock::now();
        m_SceneBVH = std::make_unique<SceneBVH>();
        m_SceneBVH->Build(GetMeshViews(), m_InstanceTransforms);
        m_SceneBVHBuildMs = MillisecondsSince(start);
        m_SceneBVHStats = m_SceneBVH->GetStats();
        METAGFX_INFO << "Scene BVH built in " << m_SceneBVHBuildMs << " ms: " << m_SceneBVHStats.triangles
                     << " triangles, " << m_SceneBVHStats.nodes << " nodes";
    }
    return !m_SceneBVH->IsEmpty();
}

bool Application::HasHardwareRayTracing() const {
    return m_Device->GetDeviceInfo().rayTracing == rhi::RayTracingSupport::Hardware;
}

std::unique_ptr<RayTracingScene> Application::CreateHardwareScene() const {
    std::vector<HardwareRayTracingScene::MeshBuffers> meshes;
    for (const auto& mesh : m_Model->GetMeshes()) {
        HardwareRayTracingScene::MeshBuffers buffers;
        if (mesh && mesh->IsValid() && mesh->GetMaterial()) {
            buffers = { mesh->GetVertexBuffer(), static_cast<uint32>(mesh->GetVertices().size()),
                        mesh->GetIndexBuffer(), static_cast<uint32>(mesh->GetIndices().size()),
                        mesh->GetMaterial()->BlocksLight() };
        }
        meshes.push_back(buffers);
    }
    return HardwareRayTracingScene::Create(m_Device, meshes, m_InstanceTransforms);
}

// Null if there is nothing to trace or the GPU cannot. Must not be called while recording a frame.
RayTracingScene* Application::EnsureRayTracingScene() {
    if (m_RayTracingScene) return m_RayTracingScene.get();
    if (!m_Model || !m_Model->IsValid()) return nullptr;

    if (m_UseHardwareRayTracing && HasHardwareRayTracing()) {
        const auto start = std::chrono::steady_clock::now();
        m_RayTracingScene = CreateHardwareScene();
        m_RayTracingBuildMs = MillisecondsSince(start);
    } else if (EnsureSceneBVH()) {
        const auto start = std::chrono::steady_clock::now();
        m_RayTracingScene = ComputeRayTracingScene::Create(m_Device, *m_SceneBVH);
        m_RayTracingBuildMs = MillisecondsSince(start);
    }
    return m_RayTracingScene.get();
}

// Before recording a frame. Returns false to draw the usual image instead.
bool Application::PrepareRayTracedView() {
    const auto swapChain = m_Device->GetSwapChain();
    const uint32 width = swapChain->GetWidth(), height = swapChain->GetHeight();
    if (ShowsPathTracedView()) {
        if (CreatePathTracedView() && m_PathTracedView->Prepare(width, height)) return true;
    } else {
        if (CreateRayTracingView() && m_RayTracingView->Prepare(width, height)) return true;
    }
    m_ShowRayTracedView = false;  // Trying again every frame would be slow
    m_RayTracingStatus = "The GPU cannot trace this model";
    METAGFX_WARN << "Ray-traced view: " << m_RayTracingStatus;
    return false;
}

std::vector<const Material*> Application::GetMeshMaterials() const {
    std::vector<const Material*> materials;
    for (const auto& mesh : m_Model->GetMeshes()) materials.push_back(mesh ? mesh->GetMaterial() : nullptr);
    return materials;
}

// Both views use the same one. False if the GPU cannot do it.
bool Application::EnsureRayTracingMaterials() {
    if (!EnsureRayTracingScene()) return false;
    if (!m_RayTracingMaterials) {
        m_RayTracingMaterials = RayTracingMaterials::Create(m_Device, GetMeshViews(), GetMeshMaterials(), m_InstanceTransforms);
    }
    return m_RayTracingMaterials != nullptr;
}

// If it does not exist yet
bool Application::CreateRayTracingView() {
    if (m_RayTracingView) return true;
    if (!EnsureRayTracingMaterials()) return false;
    // Without a skybox, something has to take its place
    const RayTracingLighting lighting{ m_Scene->GetLightBuffer(), m_IrradianceMap, m_PrefilteredMap,
                                       m_EnvironmentMap ? m_EnvironmentMap : m_IrradianceMap, m_BRDF_LUT, m_CubemapSampler };
    m_RayTracingView = RayTracingView::Create(m_Device, *m_RayTracingScene, *m_RayTracingMaterials, lighting);
    m_Device->SetActiveDescriptorSetLayout(m_DescriptorSet[0]);  // Changed to create the pipelines
    return m_RayTracingView != nullptr;
}

// What the path tracer needs: the scene, its materials and what glows
bool Application::EnsureRayTracingLights() {
    if (!EnsureRayTracingMaterials()) return false;
    if (m_RayTracingMaterials->HasLights()) return true;
    m_Device->WaitIdle();  // The other view may be using the buffer that gets the lights
    if (!m_RayTracingMaterials->AddLights(GetMeshViews(), GetMeshMaterials())) return false;
    if (m_RayTracingView) m_RayTracingView->SetScene(*m_RayTracingScene, *m_RayTracingMaterials);
    return true;
}

bool Application::CreatePathTracedView() {
    const PathTracerLighting lighting = MakePathTracerLighting();
    if (m_PathTracedView && m_PathTracedView->GetSky() == lighting.sky) return true;
    if (!EnsureRayTracingLights()) return false;
    m_Device->WaitIdle();  // There may be one with another sky
    m_PathTracedView = PathTracedView::Create(m_Device, *m_RayTracingScene, *m_RayTracingMaterials, lighting);
    m_Device->SetActiveDescriptorSetLayout(m_DescriptorSet[0]);
    return m_PathTracedView != nullptr;
}

PathTracerLighting Application::MakePathTracerLighting() {
    PathTracerLighting lighting;
    lighting.sky = GetPathTracerSky();
    if (m_HasDefaultLights && lighting.sky) return lighting;  // They stand in for a sky that the other views cannot use
    for (const auto& light : m_Scene->GetLights()) {
        lighting.lights.push_back(light->ToGPUData());
        lighting.shapes.push_back(light->ToGPUShape());
    }
    return lighting;
}

// The same as for the rasterizer
RayTracingViewSettings Application::MakeRayTracingViewSettings() const {
    const ModelPushConstants model = MakeModelPushConstants();
    RayTracingViewSettings settings;
    settings.mode = m_RayTracingViewMode;
    settings.distanceScale = glm::distance(m_Camera->GetPosition(), m_Camera->GetOrbitTarget());
    settings.exposure = model.exposure;
    settings.ambientLight = glm::vec3(model.ambientLight);
    settings.enableIBL = model.enableIBL != 0;
    settings.iblIntensity = model.iblIntensity;
    settings.shadowedLights = m_EnableShadows ? model.tracedLights : 0;
    settings.shadowRays = model.shadowRays;
    settings.shadowBias = m_ShadowBias * GetShadowBounds().radius;
    settings.showSkybox = m_ShowSkybox && m_EnvironmentMap;
    settings.skyboxLOD = m_SkyboxLOD;
    return settings;
}

void Application::ReleaseRayTracingScene() {
    if (m_RayTracingScene) m_Device->WaitIdle();  // Frames in flight may use them
    m_RayTracingView.reset();
    m_PathTracedView.reset();
    m_RayTracingMaterials.reset();
    m_RayTracingScene.reset();
    m_TraceBindingsChanged = UsesTracedShadows();  // Those still in use keep their buffers until then
    m_RayTracingStatus.clear();
}

// After a change of m_InstanceTransforms
void Application::UpdateSceneBVHInstances() {
    m_PickedSurface.reset();
    m_RayTracingStatus.clear();
    if (m_SceneBVH) {
        m_SceneBVH->SetTransforms(m_InstanceTransforms);
        m_SceneBVHStats = m_SceneBVH->GetStats();
    }

    bool updated = true;
    if (auto* hardware = dynamic_cast<HardwareRayTracingScene*>(m_RayTracingScene.get())) {
        updated = hardware->SetTransforms(m_InstanceTransforms);
    } else if (auto* compute = dynamic_cast<ComputeRayTracingScene*>(m_RayTracingScene.get())) {
        updated = compute->SetInstances(*m_SceneBVH);
    }
    if (!updated) ReleaseRayTracingScene();
    if (m_RayTracingMaterials) {
        if (m_RayTracingMaterials->SetTransforms(m_InstanceTransforms)) {
            if (m_RayTracingView) m_RayTracingView->SetScene(*m_RayTracingScene, *m_RayTracingMaterials);
            if (m_PathTracedView) m_PathTracedView->SetScene(*m_RayTracingScene, *m_RayTracingMaterials);
        } else {
            ReleaseRayTracingScene();
        }
    }
    m_TraceBindingsChanged = UsesTracedShadows();
}

void Application::ReleaseSceneBVH() {
    ReleaseRayTracingScene();
    m_SceneBVH.reset();
    m_SceneBVHStats = {};
    m_PickedSurface.reset();
    m_NormalsImageStatus.clear();
}

void Application::PickSurface(const glm::vec2& screen) {
    m_PickedSurface.reset();
    if (!EnsureSceneBVH()) return;

    PickedSurface picked;
    if (!m_SceneBVH->Intersect(m_Camera->GetRay(screen), picked.hit)) return;

    const Mesh& mesh = *m_Model->GetMeshes()[picked.hit.mesh];
    picked.surface = m_SceneBVH->GetSurface(picked.hit, { mesh.GetVertices(), mesh.GetIndices() });
    picked.distance = glm::distance(m_Camera->GetPosition(), picked.surface.position);

    const Material& material = *mesh.GetMaterial();
    picked.albedo = material.GetAlbedo();
    picked.emissive = material.GetEmissiveFactor();
    picked.roughness = material.GetRoughness();
    picked.metallic = material.GetMetallic();
    picked.textureFlags = material.GetTextureFlags();
    picked.mirror = material.IsMirror();
    m_PickedSurface = picked;
}

// Traces the current view and saves it with the colors of the Normals shadow debug mode
void Application::SaveNormalsImage() {
    if (!EnsureSceneBVH()) {
        m_NormalsImageStatus = "Nothing to trace";
        return;
    }

    const auto swapChain = m_Device->GetSwapChain();
    const uint32 width = swapChain->GetWidth(), height = swapChain->GetHeight();
    const std::vector<SceneBVH::MeshView> meshes = GetMeshViews();
    std::vector<uint8> pixels(static_cast<size_t>(width) * height * 3, 0);

    const auto start = std::chrono::steady_clock::now();
    std::atomic<uint32> nextRow{ 0 };
    auto traceRows = [&]() {
        for (uint32 y = nextRow++; y < height; y = nextRow++) {
            uint8* pixel = &pixels[static_cast<size_t>(y) * width * 3];
            for (uint32 x = 0; x < width; ++x, pixel += 3) {
                SceneRayHit hit;
                const Ray ray = m_Camera->GetRay((glm::vec2(x, y) + 0.5f) / glm::vec2(width, height));
                if (!m_SceneBVH->Intersect(ray, hit)) continue;
                const glm::vec3 normal = m_SceneBVH->GetSurface(hit, meshes[hit.mesh]).normal;
                for (int i = 0; i < 3; ++i) {
                    pixel[i] = static_cast<uint8>(glm::clamp(normal[i] * 0.5f + 0.5f, 0.0f, 1.0f) * 255.0f + 0.5f);
                }
            }
        }
    };
    const uint32 threadCount = std::max(1u, std::thread::hardware_concurrency());
    std::vector<std::thread> threads;
    for (uint32 i = 1; i < threadCount; ++i) threads.emplace_back(traceRows);
    traceRows();
    for (std::thread& thread : threads) thread.join();
    const float ms = MillisecondsSince(start);

    SDL_Surface* image = SDL_CreateSurfaceFrom(static_cast<int>(width), static_cast<int>(height),
                                               SDL_PIXELFORMAT_RGB24, pixels.data(), static_cast<int>(width) * 3);
    const bool saved = image && SDL_SaveBMP(image, NORMALS_IMAGE);
    if (!saved) {
        m_NormalsImageStatus = std::string("Could not save the image: ") + SDL_GetError();
        METAGFX_ERROR << m_NormalsImageStatus;
    } else {
        std::error_code error;
        const std::string path = std::filesystem::absolute(NORMALS_IMAGE, error).string();
        char text[128];
        snprintf(text, sizeof(text), "%ux%u in %.0f ms, %.1f million rays/s on %u thread(s)\n", width, height, ms,
                 static_cast<float>(width) * height / (ms * 1000.0f), threadCount);
        m_NormalsImageStatus = text + (error ? std::string(NORMALS_IMAGE) : path);
        METAGFX_INFO << "Ray-cast normals: " << m_NormalsImageStatus;
    }
    SDL_DestroySurface(image);
}

// One through the center of each pixel, row by row
std::vector<Ray> Application::GetViewRays() const {
    const auto swapChain = m_Device->GetSwapChain();
    const uint32 width = swapChain->GetWidth(), height = swapChain->GetHeight();
    std::vector<Ray> rays;
    rays.reserve(static_cast<size_t>(width) * height);
    for (uint32 y = 0; y < height; ++y) {
        for (uint32 x = 0; x < width; ++x) {
            rays.push_back(m_Camera->GetRay((glm::vec2(x, y) + 0.5f) / glm::vec2(width, height)));
        }
    }
    return rays;
}

// Traces the current view on the GPU and the CPU
void Application::CompareRayTracing() {
    if (!EnsureSceneBVH()) {
        m_RayTracingStatus = "Nothing to trace";
        return;
    }
    const RayTracingScene* scene = EnsureRayTracingScene();
    if (!scene) {
        m_RayTracingStatus = "The GPU cannot trace this model";
        return;
    }
    RayTracingComparison comparison;
    if (!CompareWithCPU(m_Device, *scene, *m_SceneBVH, GetViewRays(), comparison)) {
        m_RayTracingStatus = "The GPU returned no results";
        return;
    }
    m_RayTracingStatus = comparison.ToString();
    const bool hardware = scene->GetPath() == rhi::RayTracingSupport::Hardware;
    METAGFX_INFO << (hardware ? "Hardware" : "Compute") << " ray tracing compared with the CPU:\n" << m_RayTracingStatus;
}

void Application::DrawPathTracerControls() {
    PathTracerSettings& settings = m_PathTracedViewSettings;
    if (m_PathTracedView) {
        ImGui::Text("%u samples per pixel, one in %.0f ms", m_PathTracedView->GetSamples(), m_PathTracedView->GetSampleMs());
        ImGui::SameLine();
        if (ImGui::SmallButton("Restart")) m_PathTracedView->Restart();
        ImGui::BeginDisabled(m_PathTracedView->GetSamples() == 0);
        const std::string name = "path_traced_" + std::to_string(m_PathTracedView->GetSamples());
        if (ImGui::Button("Save PNG")) m_PendingPathTracedImage = name + ".png";
        ImGui::SameLine();
        if (ImGui::Button("Save HDR")) m_PendingPathTracedImage = name + ".pfm";
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
            ImGui::SetTooltip("Linear colors without exposure, as a PFM file.\n"
                              "Both go to the folder that the application runs in.");
        }
    }
    if (m_HasDefaultLights && !m_SkyLight) {
        ImGui::Checkbox("Environment", &m_UseDefaultSky);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Light from the skybox. Off: from the default lights");
    }
    int bounces = static_cast<int>(settings.maxBounces);
    if (ImGui::SliderInt("Max Bounces", &bounces, 0, 64, "%d", ImGuiSliderFlags_AlwaysClamp)) settings.maxBounces = static_cast<uint32>(bounces);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("0: only what glows. 1: direct light");
    int limit = static_cast<int>(settings.samples);
    if (ImGui::InputInt("Stop After", &limit, 64, 512)) settings.samples = static_cast<uint32>(std::max(limit, 0));
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Samples per pixel. 0: never");
    ImGui::Checkbox("Exact Glass", &settings.exactGlass);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Glass also bends the light of lamps. Much noisier");
}

void Application::DrawRayQueryControls() {
    ImGui::TextWrapped("Click the model to pick a surface.");
    if (ImGui::Button("Save Ray-Cast Normals")) {
        SaveNormalsImage();
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Compare with Shadow Mapping > Debug Mode > Normals.\n"
                          "Only the model is traced, at full detail: turn off\n"
                          "LOD, the ground plane, mirrors and the skybox.");
    }
    if (!m_NormalsImageStatus.empty()) {
        ImGui::TextWrapped("%s", m_NormalsImageStatus.c_str());
    }

    if (HasHardwareRayTracing()) {
        if (ImGui::Checkbox("Hardware Ray Tracing", &m_UseHardwareRayTracing)) m_RayTracingPathChanged = true;
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Off: a compute shader traverses the BVH, as on GPUs without ray tracing");
    } else {
        ImGui::TextDisabled("GPU path: compute shader");
    }
    ImGui::Checkbox("Ray-Traced View", &m_ShowRayTracedView);
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Traces one ray per pixel on the GPU every frame, or whole\n"
                          "paths of light with Path Traced.\n"
                          "Only the model is traced, at full detail.");
    }
    if (m_ShowRayTracedView) {
        const char* modes[] = { "Colors", "Normals", "Distance", "Meshes", "Instances", "Albedo", "Roughness", "Metallic", "Path Traced" };
        int mode = static_cast<int>(m_RayTracingViewMode);
        if (ImGui::Combo("Show", &mode, modes, IM_ARRAYSIZE(modes))) {
            m_RayTracingViewMode = static_cast<RayTracingViewMode>(mode);
        }
        if (ShowsPathTracedView()) DrawPathTracerControls();
    }
    if (ImGui::Button("Compare GPU with CPU")) {
        m_CompareRayTracing = true;
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Traces the current view on both and counts the differences.\n"
                          "A few pixels at the edges of the model are expected.");
    }
    if (!m_RayTracingStatus.empty()) {
        ImGui::TextUnformatted(m_RayTracingStatus.c_str());
    }

    if (m_RayTracingScene) {
        ImGui::Text("GPU memory:    %.1f MB", static_cast<double>(m_RayTracingScene->GetMemory()) / 1e6);
        if (m_RayTracingMaterials) {
            const uint64 views = (m_RayTracingView ? m_RayTracingView->GetMemory() : 0) + (m_PathTracedView ? m_PathTracedView->GetMemory() : 0);
            ImGui::Text("  and the view: %.1f MB", static_cast<double>(views + m_RayTracingMaterials->GetMemory()) / 1e6);
        }
        ImGui::Text("GPU build:     %.0f ms", m_RayTracingBuildMs);
    }
    if (!m_SceneBVH) {
        ImGui::TextDisabled("BVH: built on first use");
        return;
    }
    ImGui::Text("BVH triangles: %u", m_SceneBVHStats.triangles);
    ImGui::Text("BVH instances: %zu", m_SceneBVH->GetInstances().size());
    ImGui::Text("BVH nodes:     %u (depth %u)", m_SceneBVHStats.nodes, m_SceneBVHStats.depth);
    ImGui::Text("BVH memory:    %.1f MB", static_cast<double>(m_SceneBVHStats.memory) / 1e6);
    ImGui::Text("BVH build:     %.0f ms", m_SceneBVHBuildMs);
}

// Details of the picked surface, and a marker on it that shows its normal
void Application::DrawPickedSurface() {
    if (!m_PickedSurface) return;
    const PickedSurface& picked = *m_PickedSurface;
    const glm::vec3& position = picked.surface.position;
    const glm::vec3& normal = picked.surface.normal;

    if (const auto screen = m_Camera->ToScreen(position)) {
        const ImVec2 size = ImGui::GetIO().DisplaySize;
        const ImVec2 center(screen->x * size.x, screen->y * size.y);
        const ImU32 color = IM_COL32(255, 200, 0, 255);
        ImDrawList* drawList = ImGui::GetBackgroundDrawList();
        const float normalLength = 0.1f * glm::distance(m_Camera->GetPosition(), position);
        if (const auto tip = m_Camera->ToScreen(position + normalLength * normal)) {
            drawList->AddLine(center, ImVec2(tip->x * size.x, tip->y * size.y), color, 2.0f);
        }
        drawList->AddCircle(center, 6.0f, color, 0, 2.0f);
    }

    bool open = true;
    ImGui::SetNextWindowPos(ImVec2(ImGui::GetIO().DisplaySize.x - 20.0f, 20.0f), ImGuiCond_FirstUseEver, ImVec2(1.0f, 0.0f));
    if (ImGui::Begin("Picked Surface", &open, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("Mesh:      %u", picked.hit.mesh);
        ImGui::Text("Triangle:  %u (%s side)", picked.hit.triangle, picked.hit.frontFace ? "front" : "back");
        if (m_InstanceTransforms.size() > 1) ImGui::Text("Instance:  %u", picked.hit.instance);
        ImGui::Text("Distance:  %.3f", picked.distance);
        ImGui::Text("Position:  %.3f, %.3f, %.3f", position.x, position.y, position.z);
        ImGui::Text("Normal:    %.3f, %.3f, %.3f", normal.x, normal.y, normal.z);
        ImGui::Text("UV:        %.3f, %.3f", picked.surface.texCoord.x, picked.surface.texCoord.y);

        ImGui::SeparatorText("Material");
        ImGui::Text("Albedo:    %.3f, %.3f, %.3f", picked.albedo.x, picked.albedo.y, picked.albedo.z);
        ImGui::Text("Roughness: %.3f", picked.roughness);
        ImGui::Text("Metallic:  %.3f", picked.metallic);
        ImGui::Text("Emissive:  %.3f, %.3f, %.3f", picked.emissive.x, picked.emissive.y, picked.emissive.z);
        if (picked.mirror) ImGui::Text("Mirror");

        const char* textureNames[] = { "albedo", "normal", "metallic", "roughness", "metallic-roughness", "occlusion", "emissive" };
        std::string textures;
        for (uint32 i = 0; i < IM_ARRAYSIZE(textureNames); ++i) {
            if (picked.textureFlags & (1u << i)) textures += (textures.empty() ? "" : ", ") + std::string(textureNames[i]);
        }
        ImGui::Text("Textures:  %s", textures.empty() ? "none" : textures.c_str());
    }
    ImGui::End();
    if (!open) m_PickedSurface.reset();
}

} // namespace metagfx
