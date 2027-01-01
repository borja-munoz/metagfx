// ============================================================================
// src/app/ApplicationShadows.cpp
//
// Shadow pass: draws the scene's depth from each shadow-casting light into its own
// tile of the shadow atlas, which model.frag then samples. With ray-traced shadows, other
// versions of model.frag trace a ray to each light instead.
// ============================================================================
#include "Application.h"
#include "BindingLayout.h"
#include "metagfx/core/Logger.h"
#include "metagfx/math/Frustum.h"
#include "metagfx/rhi/Buffer.h"
#include "metagfx/rhi/CommandBuffer.h"
#include "metagfx/rhi/DescriptorSet.h"
#include "metagfx/rhi/GraphicsDevice.h"
#include "metagfx/rhi/Pipeline.h"
#include "metagfx/rhi/SwapChain.h"
#include "metagfx/scene/Mesh.h"
#include "metagfx/scene/Model.h"
#include "metagfx/scene/Scene.h"

#include <iterator>
#include <algorithm>
#include <cfloat>
#include <imgui.h>
#include <string>

namespace metagfx {

void Application::CreateShadowBuffers() {
    using namespace rhi;

    auto createUniformBuffer = [this](uint64 size) {
        BufferDesc desc{};
        desc.size        = size;
        desc.usage       = BufferUsage::Uniform;
        desc.memoryUsage = MemoryUsage::CPUToGPU;
        return m_Device->CreateBuffer(desc);
    };

    for (uint32 frame = 0; frame < 2; ++frame) {
        m_ShadowUniformBuffer[frame] = createUniformBuffer(sizeof(ShadowUniforms));

        // Each tile needs its own matrix buffer: all draws see the last value written
        for (uint32 tile = 0; tile < ShadowMap::MAX_TILES; ++tile) {
            m_ShadowPassUniformBuffer[frame][tile] = createUniformBuffer(sizeof(glm::mat4));

            DescriptorSetDesc desc;
            desc.bindings = {
                { ShadowBindings::SHADOW_UBO, DescriptorType::UniformBuffer, ShaderStage::Vertex,
                  m_ShadowPassUniformBuffer[frame][tile], nullptr, nullptr }
            };
            desc.debugName = "ShadowDescriptorSet";
            m_ShadowDescriptorSet[frame][tile] = m_Device->CreateDescriptorSet(desc);
        }
    }
}

void Application::ReleaseShadowResources() {
    m_ShadowPipeline.reset();
    m_ShadowInstanceBuffer.reset();
    for (uint32 frame = 0; frame < 2; ++frame) {
        m_ShadowUniformBuffer[frame].reset();
        for (uint32 tile = 0; tile < ShadowMap::MAX_TILES; ++tile) {
            m_ShadowDescriptorSet[frame][tile].reset();
            m_ShadowPassUniformBuffer[frame][tile].reset();
        }
    }
    m_ShadowMap.reset();
}

ShadowBounds Application::GetShadowBounds() const {
    ShadowBounds bounds = m_ShadowBounds;
    glm::vec3 minOffset(FLT_MAX), maxOffset(-FLT_MAX);
    for (const auto& transform : m_InstanceTransforms) {
        const glm::vec3 offset(transform[3]);  // Instances are only translated
        minOffset = glm::min(minOffset, offset);
        maxOffset = glm::max(maxOffset, offset);
    }
    if (!m_InstanceTransforms.empty()) {
        const float spread = 0.5f * glm::length(maxOffset - minOffset);
        bounds.center += 0.5f * (minOffset + maxOffset);
        bounds.radius += spread;
        bounds.depthRadius += spread;
    }
    return bounds;
}

void Application::RenderShadowPass(Ref<rhi::CommandBuffer> cmd) {
    using namespace rhi;

    const bool hasModel = m_Model && m_Model->IsValid();
    const ShadowBounds bounds = GetShadowBounds();

    static const std::vector<std::unique_ptr<Light>> noLights;
    m_ShadowMap->Update(hasModel && m_EnableShadows && (!UsesTracedShadows() || m_SplitShadows) ? m_Scene->GetLights() : noLights, bounds);

    // Written every frame, so a scene without shadow lights does not keep the previous one's
    const ShadowUniforms uniforms = m_ShadowMap->GetUniforms(m_ShadowBias * bounds.radius,
                                                              UsesTracedShadows() ? m_ShadowDebugLight : m_ShadowDebugTile);
    m_ShadowUniformBuffer[m_CurrentFrame]->CopyData(&uniforms, sizeof(uniforms));

    // Runs even without tiles: the model shader always has the atlas bound, so it must be readable
    ClearValue depthClear{};
    depthClear.depthStencil.depth = 1.0f;
    cmd->BeginRendering({}, m_ShadowMap->GetDepthTexture(), { depthClear });

    const uint32 tileSize = m_ShadowMap->GetTileSize();
    const auto& tiles = m_ShadowMap->GetTiles();
    if (!tiles.empty()) {
        cmd->BindPipeline(m_ShadowPipeline);
    }

    for (uint32 tile = 0; tile < tiles.size(); ++tile) {
        // A spot light can point away from the scene
        if (m_EnableFrustumCulling &&
            !Frustum::FromViewProjection(tiles[tile].lightSpace).IntersectsSphere(bounds.center, bounds.radius)) {
            continue;
        }

        const glm::mat4 lightMatrix = m_ShadowMap->GetDepthPassMatrix(tile);
        m_ShadowPassUniformBuffer[m_CurrentFrame][tile]->CopyData(&lightMatrix, sizeof(lightMatrix));

        const glm::uvec2 origin = m_ShadowMap->GetTileOrigin(tile);
        Viewport viewport{};
        viewport.x = static_cast<float>(origin.x);
        viewport.y = static_cast<float>(origin.y);
        viewport.width = static_cast<float>(tileSize);
        viewport.height = static_cast<float>(tileSize);
        viewport.minDepth = 0.0f;
        viewport.maxDepth = 1.0f;
        cmd->SetViewport(viewport);

        Rect2D scissor{};
        scissor.x = static_cast<int32>(origin.x);
        scissor.y = static_cast<int32>(origin.y);
        scissor.width = tileSize;
        scissor.height = tileSize;
        cmd->SetScissor(scissor);

        cmd->BindDescriptorSet(m_ShadowPipeline, m_ShadowDescriptorSet[m_CurrentFrame][tile], 0);

        // The ground plane only receives shadows, so it is not drawn here. Always LOD0.
        for (const auto& mesh : m_Model->GetMeshes()) {
            if (!mesh || !mesh->IsValid()) continue;
            cmd->BindVertexBuffer(mesh->GetVertexBuffer(), 0);
            cmd->BindVertexBuffer(m_ShadowInstanceBuffer, 1);
            cmd->BindIndexBuffer(mesh->GetIndexBuffer(0));
            cmd->DrawIndexed(mesh->GetIndexCount(0), static_cast<uint32>(m_InstanceTransforms.size()));
            m_Metrics.drawCalls++;
        }
    }

    cmd->EndRendering();
}

DirectionalLight* Application::GetMainDirectionalLight() const {
    for (const auto& light : m_Scene->GetLights()) {
        if (light->GetType() == LightType::Directional) {
            return static_cast<DirectionalLight*>(light.get());
        }
    }
    return nullptr;
}

void Application::OnShadowSceneLoaded() {
    m_ShadowDebugLight = -1;
    m_ShadowBounds = m_Model ? FitShadowBounds(*m_Model) : ShadowBounds{};
    if (const DirectionalLight* light = GetMainDirectionalLight()) {
        m_LightDirection = m_SceneLightDirection = light->GetDirection();
    }
}

const Application::TracedPipelines& Application::GetTracedPipelines() const {
    return m_TracedPipelines[m_ShadowsUseHardware];
}

const Ref<rhi::Pipeline>& Application::GetModelPipeline() const {
    return UsesTracedShadows() ? GetTracedPipelines().color : m_ModelPipeline;
}

// Before recording a frame. Both methods need their own descriptor sets, which are rebuilt when it changes.
void Application::UpdateShadowMethod() {
    const RayTracingScene* scene = nullptr;
    if (m_TraceShadows && m_EnableShadows && m_Model && m_Model->IsValid()) {
        scene = EnsureRayTracingScene();
        if (!scene) {
            m_TraceShadows = false;  // Trying again every frame would be slow
            m_TraceShadowsStatus = "The GPU cannot trace this model";
            METAGFX_WARN << "Ray-traced shadows: " << m_TraceShadowsStatus;
        }
    }
    if (!m_TraceBindingsChanged && (scene != nullptr) == UsesTracedShadows()) return;

    m_Device->WaitIdle();  // Frames in flight may use the old sets
    m_TraceBindingsChanged = false;
    m_TraceBindings.clear();
    if (scene) {
        m_TraceBindings = scene->GetBindings(rhi::ShaderStage::Fragment, BINDING(m_Config.graphicsAPI, ModelBindings::TRACE));
    }
    CreateGroundPlaneDescriptorSets();
    if (m_Model) BuildMeshDescriptorSets(m_MeshDescriptorSets, m_UniformBuffers, m_ModelPushConstantBuffer);
    m_ReflectionMeshDescriptorSets.clear();  // Rebuilt on demand by EnsureMirrorResources
    if (!scene) return;

    // The bindings, and with them the layout, are different on each path
    m_ShadowsUseHardware = scene->GetPath() == rhi::RayTracingSupport::Hardware;
    TracedPipelines& pipelines = m_TracedPipelines[m_ShadowsUseHardware];
    if (pipelines.color) return;
    static const std::vector<uint8> DEPTH_SHADER = {
        #include "shadowmap.frag.spv.inl"
    };
    static const std::vector<uint8> COMPUTE_PATH_SHADER = {
        #include "model_traced.frag.spv.inl"
    };
    static const std::vector<uint8> HARDWARE_PATH_SHADER = {
        #include "model_traced_hardware.frag.spv.inl"
    };
    const auto& layout = m_GroundPlaneDescriptorSet[0];
    m_Device->SetActiveDescriptorSetLayout(layout);
    pipelines.depth = MakeModelPipeline(DEPTH_SHADER, layout, ModelPass::DepthOnly);
    pipelines.color = MakeModelPipeline(m_ShadowsUseHardware ? HARDWARE_PATH_SHADER : COMPUTE_PATH_SHADER, layout,
                                        ModelPass::ColorAfterDepth);
    m_Device->SetActiveDescriptorSetLayout(m_DescriptorSet[0]);
}

int Application::GetShadowRaysPerPixel() const {
    int rays = 0;
    for (const auto& light : m_Scene->GetLights()) {
        if (!light->GetCastsShadows()) continue;
        const bool hasSize = light->IsRectangle() || light->GetSize() > 0.0f;
        rays += hasSize ? std::max(m_ShadowRays, 1) : 1;
    }
    return rays;
}

// The line between both methods, which can be dragged
void Application::DrawShadowSplit() {
    if (!UsesTracedShadows() || !m_SplitShadows || m_ShowRayTracedView) return;

    constexpr float HANDLE_WIDTH = 12.0f;
    const ImVec2 size = ImGui::GetIO().DisplaySize;
    const float x = m_SplitPosition * size.x;

    // An invisible window, so that dragging does not move the camera
    ImGui::SetNextWindowPos(ImVec2(x - 0.5f * HANDLE_WIDTH, 0.0f));
    ImGui::SetNextWindowSize(ImVec2(HANDLE_WIDTH, size.y));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, ImVec2(1.0f, 1.0f));
    ImGui::Begin("##ShadowSplit", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoMove |
                 ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoFocusOnAppearing |
                 ImGuiWindowFlags_NoBringToFrontOnFocus);
    ImGui::InvisibleButton("##Handle", ImVec2(HANDLE_WIDTH, std::max(size.y, 1.0f)));
    if (ImGui::IsItemHovered() || ImGui::IsItemActive()) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
    if (ImGui::IsItemActive()) {
        m_SplitPosition = std::clamp(ImGui::GetIO().MousePos.x / size.x, 0.02f, 0.98f);
    }
    ImGui::End();
    ImGui::PopStyleVar(2);

    ImDrawList* draw = ImGui::GetBackgroundDrawList();
    draw->AddLine(ImVec2(x, 0.0f), ImVec2(x, size.y), IM_COL32(0, 0, 0, 160), 4.0f);
    draw->AddLine(ImVec2(x, 0.0f), ImVec2(x, size.y), IM_COL32(255, 255, 255, 255), 2.0f);
    const auto drawLabel = [&](const char* text, bool left) {
        const ImVec2 textSize = ImGui::CalcTextSize(text);
        const ImVec2 position(left ? x - textSize.x - 12.0f : x + 12.0f, 10.0f);
        draw->AddRectFilled(ImVec2(position.x - 5.0f, position.y - 3.0f),
                            ImVec2(position.x + textSize.x + 5.0f, position.y + textSize.y + 3.0f),
                            IM_COL32(0, 0, 0, 160), 3.0f);
        draw->AddText(position, IM_COL32(255, 255, 255, 255), text);
    };
    drawLabel("Shadow maps", true);
    drawLabel("Ray traced", false);
}

void Application::DrawShadowControls() {
    ImGui::Checkbox("Enable Shadows", &m_EnableShadows);
    ImGui::Checkbox("Show Ground Plane", &m_ShowGroundPlane);

    if (DirectionalLight* light = GetMainDirectionalLight()) {
        ImGui::Spacing();
        ImGui::Text("Main Directional Light:");
        bool changed = ImGui::SliderFloat("Light X", &m_LightDirection.x, -2.0f, 2.0f);
        changed |= ImGui::SliderFloat("Light Y", &m_LightDirection.y, -2.0f, 2.0f);
        changed |= ImGui::SliderFloat("Light Z", &m_LightDirection.z, -2.0f, 2.0f);
        if (ImGui::Button("Reset Light Direction")) {
            m_LightDirection = m_SceneLightDirection;
            changed = true;
        }
        if (changed && glm::length(m_LightDirection) > 1e-3f) {
            light->SetDirection(m_LightDirection);
        }
    }

    if (!m_EnableShadows) return;

    ImGui::Spacing();
    int method = !m_TraceShadows ? 0 : m_SplitShadows ? 2 : 1;
    if (ImGui::Combo("Method", &method, "Shadow Maps\0Ray Traced\0Side by Side\0")) {
        m_TraceShadows = method > 0;
        m_SplitShadows = method == 2;
        m_TraceShadowsStatus.clear();
        if (m_TraceShadows && m_ShadowDebugMode == 3) m_ShadowDebugMode = 0;  // There are no tiles
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Ray Traced: rays from every pixel to every light, point lights included.\n"
                          "Glass and the meshes of lights cast no shadows.\n"
                          "The model is drawn at full detail.\n"
                          "Side by Side: shadow maps on the left, ray traced on the right. Drag the line.");
    }
    if (!m_TraceShadowsStatus.empty()) ImGui::TextDisabled("%s", m_TraceShadowsStatus.c_str());
    if (m_TraceShadows) {
        static constexpr int RAYS[] = { 0, 1, 4, 16 };
        int option = static_cast<int>(std::find(std::begin(RAYS), std::end(RAYS), m_ShadowRays) - std::begin(RAYS));
        if (ImGui::Combo("Edges", &option, "Hard\0Soft, 1 ray per light\0Soft, 4 rays per light\0Soft, 16 rays per light\0")) {
            m_ShadowRays = RAYS[option];
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Soft edges depend on the size of each light. Few rays look grainy.");
        }
        // Not all are traced: surfaces that face away from a light need none
        const int rays = GetShadowRaysPerPixel();
        const auto swapChain = m_Device->GetSwapChain();
        const float pixels = static_cast<float>(swapChain->GetWidth()) * static_cast<float>(swapChain->GetHeight()) *
                             (m_SplitShadows ? 1.0f - m_SplitPosition : 1.0f);
        ImGui::Text("Rays: up to %d per pixel, %.1f M per frame", rays, static_cast<float>(rays) * pixels / 1e6f);
        if (rays >= 16) ImGui::TextDisabled("This many can be slow");
    }
    ImGui::SliderFloat("Shadow Bias", &m_ShadowBias, 0.0f, 0.01f, "%.4f");

    if (m_TraceShadows) {
        ImGui::Text("Shadow-Casting Lights:");
    } else {
        ImGui::Text("Shadow-Casting Lights (max %u):", ShadowMap::MAX_TILES);
    }
    const auto& lights = m_Scene->GetLights();
    bool anyEligible = false;
    for (uint32 i = 0; i < lights.size(); ++i) {
        Light& light = *lights[i];
        if (!m_TraceShadows && !ShadowMap::CanCastShadows(light)) continue;
        anyEligible = true;

        const char* type = light.GetType() == LightType::Directional ? "Directional"
                         : light.GetType() == LightType::Point ? "Point"
                         : light.GetType() == LightType::Area ? "Area" : "Spot";
        const std::string label = std::string(type) + "##shadow" + std::to_string(i);
        bool casts = light.GetCastsShadows();
        if (ImGui::Checkbox(label.c_str(), &casts)) {
            light.SetCastsShadows(casts);
        }
        ImGui::SameLine();
        const int tile = m_ShadowMap->FindTile(i);
        if (tile >= 0) {
            ImGui::TextDisabled("light %u, tile %d", i, tile);
        } else {
            ImGui::TextDisabled("light %u", i);
        }
        if (!m_TraceShadows || m_ShadowRays == 0 || !casts) continue;

        ImGui::Indent();
        ImGui::SetNextItemWidth(120.0f);
        if (light.IsRectangle()) {
            ImGui::TextDisabled("Rectangle, %.2f x %.2f", 2.0f * glm::length(light.GetHalfU()), 2.0f * glm::length(light.GetHalfV()));
        } else {
            const bool directional = light.GetType() == LightType::Directional;
            const std::string sizeLabel = std::string(directional ? "Angle" : "Radius") + "##size" + std::to_string(i);
            float size = light.GetSize();
            if (ImGui::SliderFloat(sizeLabel.c_str(), &size, 0.0f, directional ? 10.0f : 0.2f * m_ShadowBounds.radius,
                                   directional ? "%.2f deg" : "%.3f", ImGuiSliderFlags_Logarithmic)) {
                light.SetSize(size);
            }
        }
        ImGui::Unindent();
    }
    if (!anyEligible) {
        ImGui::TextDisabled(m_TraceShadows ? "No lights in this scene" : "No directional or spot lights in this scene");
        if (!m_TraceShadows && !lights.empty()) {
            ImGui::TextDisabled("The Ray Traced method works with its lights");
        }
    }

    ImGui::Spacing();
    ImGui::Combo("Debug Mode", &m_ShadowDebugMode,
                 m_TraceShadows ? "Off\0Shadow Factor\0Normals\0" : "Off\0Shadow Factor\0Normals\0Tile Coordinates\0");
    if (m_ShadowDebugMode == 1) {
        ImGui::TextDisabled("White = lit, black = shadowed");
    } else if (m_ShadowDebugMode == 3) {
        ImGui::TextDisabled("RG = tile UV, B = depth, magenta = outside");
    }
    if (m_TraceShadows && m_ShadowDebugMode == 1 && !lights.empty()) {
        ImGui::SliderInt("Light", &m_ShadowDebugLight, -1, static_cast<int>(lights.size()) - 1,
                         m_ShadowDebugLight < 0 ? "All" : "%d");
    }
    if (!m_TraceShadows && (m_ShadowDebugMode == 1 || m_ShadowDebugMode == 3)) {
        ImGui::SliderInt("Tile", &m_ShadowDebugTile, -1, ShadowMap::MAX_TILES - 1,
                         m_ShadowDebugTile < 0 ? "All" : "%d");
    }
}

} // namespace metagfx
