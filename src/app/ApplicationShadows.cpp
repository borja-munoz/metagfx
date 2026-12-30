// ============================================================================
// src/app/ApplicationShadows.cpp
//
// Shadow pass: draws the scene's depth from each shadow-casting light into its own
// tile of the shadow atlas, which model.frag then samples.
// ============================================================================
#include "Application.h"
#include "BindingLayout.h"
#include "metagfx/math/Frustum.h"
#include "metagfx/rhi/Buffer.h"
#include "metagfx/rhi/CommandBuffer.h"
#include "metagfx/rhi/DescriptorSet.h"
#include "metagfx/rhi/GraphicsDevice.h"
#include "metagfx/rhi/Pipeline.h"
#include "metagfx/scene/Mesh.h"
#include "metagfx/scene/Model.h"
#include "metagfx/scene/Scene.h"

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

void Application::RenderShadowPass(Ref<rhi::CommandBuffer> cmd) {
    using namespace rhi;

    const bool hasModel = m_Model && m_Model->IsValid();

    // Grow the model's bounds to cover every instance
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

    static const std::vector<std::unique_ptr<Light>> noLights;
    m_ShadowMap->Update(hasModel && m_EnableShadows ? m_Scene->GetLights() : noLights, bounds);

    // Written every frame, so a scene without shadow lights does not keep the previous one's
    const ShadowUniforms uniforms = m_ShadowMap->GetUniforms(m_ShadowBias * bounds.radius, m_ShadowDebugTile);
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
    m_ShadowBounds = m_Model ? FitShadowBounds(*m_Model) : ShadowBounds{};
    if (const DirectionalLight* light = GetMainDirectionalLight()) {
        m_LightDirection = m_SceneLightDirection = light->GetDirection();
    }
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
    ImGui::SliderFloat("Shadow Bias", &m_ShadowBias, 0.0f, 0.01f, "%.4f");

    ImGui::Text("Shadow-Casting Lights (max %u):", ShadowMap::MAX_TILES);
    const auto& lights = m_Scene->GetLights();
    bool anyEligible = false;
    for (uint32 i = 0; i < lights.size(); ++i) {
        Light& light = *lights[i];
        if (!ShadowMap::CanCastShadows(light)) continue;
        anyEligible = true;

        const char* type = light.GetType() == LightType::Directional ? "Directional" : "Spot";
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
    }
    if (!anyEligible) {
        ImGui::TextDisabled("No directional or spot lights in this scene");
    }

    ImGui::Spacing();
    ImGui::Combo("Debug Mode", &m_ShadowDebugMode,
                 "Off\0Shadow Factor\0Normals\0Tile Coordinates\0");
    if (m_ShadowDebugMode == 1) {
        ImGui::TextDisabled("White = lit, black = shadowed");
    } else if (m_ShadowDebugMode == 3) {
        ImGui::TextDisabled("RG = tile UV, B = depth, magenta = outside");
    }
    if (m_ShadowDebugMode == 1 || m_ShadowDebugMode == 3) {
        ImGui::SliderInt("Tile", &m_ShadowDebugTile, -1, ShadowMap::MAX_TILES - 1,
                         m_ShadowDebugTile < 0 ? "All" : "%d");
    }
}

} // namespace metagfx
