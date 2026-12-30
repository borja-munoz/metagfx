// ============================================================================
// src/scene/ShadowMap.cpp
// ============================================================================
#include "metagfx/scene/ShadowMap.h"
#include "metagfx/core/Logger.h"
#include "metagfx/scene/Mesh.h"
#include "metagfx/scene/Model.h"
#include <algorithm>
#include <limits>
#include <glm/gtc/matrix_transform.hpp>

namespace metagfx {

namespace {

glm::mat4 LookAlong(const glm::vec3& position, const glm::vec3& direction) {
    // Any up vector works as long as it is not parallel to the direction
    const glm::vec3 up = std::abs(direction.y) > 0.99f ? glm::vec3(1.0f, 0.0f, 0.0f)
                                                       : glm::vec3(0.0f, 1.0f, 0.0f);
    return glm::lookAt(position, position + direction, up);
}

glm::mat4 DirectionalMatrix(const DirectionalLight& light, const ShadowBounds& bounds) {
    const glm::vec3 direction = light.GetDirection();
    const float r = bounds.radius;
    return glm::orthoRH_ZO(-r, r, -r, r, 0.0f, 2.0f * bounds.depthRadius) *
           LookAlong(bounds.center - direction * bounds.depthRadius, direction);
}

glm::mat4 SpotMatrix(const SpotLight& light, const ShadowBounds& bounds) {
    // Depth precision depends on near/far, so keep them close to the scene
    const float distance  = glm::length(bounds.center - light.GetPosition());
    const float farPlane  = glm::min(light.GetRange(), distance + bounds.radius);
    const float nearPlane = glm::clamp(distance - bounds.radius, 0.005f * farPlane, 0.5f * farPlane);
    // The extra degree leaves room for the PCF kernel around the cone's edge
    const float fov = glm::radians(glm::min(2.0f * light.GetOuterConeAngle() + 1.0f, 170.0f));

    return glm::perspectiveRH_ZO(fov, 1.0f, nearPlane, farPlane) *
           LookAlong(light.GetPosition(), light.GetDirection());
}

} // namespace

ShadowBounds FitShadowBounds(const Model& model) {
    struct Box {
        glm::vec3 min{ std::numeric_limits<float>::max() };
        glm::vec3 max{ std::numeric_limits<float>::lowest() };
        void Add(const glm::vec3& p) { min = glm::min(min, p); max = glm::max(max, p); }
        void Add(const Box& b) { min = glm::min(min, b.min); max = glm::max(max, b.max); }
        float Radius() const { return 0.5f * glm::length(max - min); }
    };

    std::vector<Box> boxes;
    for (const auto& mesh : model.GetMeshes()) {
        if (!mesh || mesh->GetVertices().empty()) continue;
        Box box;
        for (const auto& vertex : mesh->GetVertices()) box.Add(vertex.position);
        boxes.push_back(box);
    }
    if (boxes.empty()) return {};

    std::sort(boxes.begin(), boxes.end(),
              [](const Box& a, const Box& b) { return a.Radius() < b.Radius(); });

    // Boxes run from small to large: cut before the first one that multiplies the size so far.
    // Starting halfway keeps ordinary small details from counting as the content.
    Box content;
    size_t used = 0;
    for (; used < boxes.size(); ++used) {
        if (used * 2 >= boxes.size() && used > 0 &&
            boxes[used].Radius() > 4.0f * content.Radius()) {
            break;
        }
        content.Add(boxes[used]);
    }

    ShadowBounds bounds;
    bounds.center = 0.5f * (content.min + content.max);
    bounds.radius = content.Radius();

    Box all = content;
    for (size_t i = used; i < boxes.size(); ++i) all.Add(boxes[i]);
    bounds.depthRadius = glm::length(0.5f * (all.min + all.max) - bounds.center) + all.Radius();

    METAGFX_INFO << "Shadow bounds: radius " << bounds.radius << " (whole scene "
                 << bounds.depthRadius << "), " << boxes.size() - used << " oversized mesh(es) left out";
    return bounds;
}

ShadowMap::ShadowMap(Ref<rhi::GraphicsDevice> device, uint32 tileSize)
    : m_Device(device)
    , m_TileSize(tileSize) {

    const uint32 atlasSize = tileSize * TILES_PER_ROW;

    rhi::TextureDesc depthDesc{};
    depthDesc.type = rhi::TextureType::Texture2D;
    depthDesc.width = atlasSize;
    depthDesc.height = atlasSize;
    depthDesc.format = rhi::Format::D32_SFLOAT;
    depthDesc.usage = rhi::TextureUsage::DepthStencilAttachment | rhi::TextureUsage::Sampled;
    depthDesc.mipLevels = 1;
    depthDesc.arrayLayers = 1;
    depthDesc.debugName = "ShadowMap_Depth";
    m_DepthTexture = device->CreateTexture(depthDesc);

    rhi::SamplerDesc samplerDesc{};
    samplerDesc.minFilter = rhi::Filter::Linear;
    samplerDesc.magFilter = rhi::Filter::Linear;
    samplerDesc.mipmapMode = rhi::Filter::Linear;
    samplerDesc.addressModeU = rhi::SamplerAddressMode::ClampToEdge;
    samplerDesc.addressModeV = rhi::SamplerAddressMode::ClampToEdge;
    samplerDesc.addressModeW = rhi::SamplerAddressMode::ClampToEdge;
    samplerDesc.enableCompare = true;
    samplerDesc.compareOp = rhi::CompareOp::LessOrEqual;
    m_Sampler = device->CreateSampler(samplerDesc);

    METAGFX_INFO << "Shadow atlas created: " << atlasSize << "x" << atlasSize
                 << ", " << MAX_TILES << " tiles";
}

bool ShadowMap::CanCastShadows(const Light& light) {
    return light.GetType() == LightType::Directional || light.GetType() == LightType::Spot;
}

void ShadowMap::Update(const std::vector<std::unique_ptr<Light>>& lights,
                       const ShadowBounds& bounds) {
    m_Tiles.clear();

    ShadowBounds padded = bounds;
    padded.radius = glm::max(bounds.radius, 1e-3f) * 1.01f;  // Keep silhouettes off the tile edge
    padded.depthRadius = glm::max(bounds.depthRadius * 1.01f, padded.radius);

    for (uint32 i = 0; i < lights.size() && m_Tiles.size() < MAX_TILES; ++i) {
        const Light& light = *lights[i];
        if (!light.GetCastsShadows() || !CanCastShadows(light)) continue;

        m_Tiles.push_back({ i, light.GetType() == LightType::Directional
            ? DirectionalMatrix(static_cast<const DirectionalLight&>(light), padded)
            : SpotMatrix(static_cast<const SpotLight&>(light), padded) });
    }
}

int ShadowMap::FindTile(uint32 lightIndex) const {
    for (size_t i = 0; i < m_Tiles.size(); ++i) {
        if (m_Tiles[i].lightIndex == lightIndex) return static_cast<int>(i);
    }
    return -1;
}

glm::uvec2 ShadowMap::GetTileOrigin(uint32 tile) const {
    return glm::uvec2(tile % TILES_PER_ROW, tile / TILES_PER_ROW) * m_TileSize;
}

glm::mat4 ShadowMap::GetDepthPassMatrix(uint32 tile) const {
    const glm::mat4& lightSpace = m_Tiles[tile].lightSpace;
    if (m_Device->GetDeviceInfo().api == rhi::GraphicsAPI::Vulkan) {
        return lightSpace;
    }
    return glm::scale(glm::mat4(1.0f), glm::vec3(1.0f, -1.0f, 1.0f)) * lightSpace;
}

ShadowUniforms ShadowMap::GetUniforms(float bias, int debugTile) const {
    ShadowUniforms uniforms{};
    uniforms.lightIndex = glm::ivec4(-1);
    uniforms.bias = bias;
    uniforms.debugTile = debugTile;

    for (uint32 i = 0; i < m_Tiles.size(); ++i) {
        uniforms.lightSpace[i] = m_Tiles[i].lightSpace;
        uniforms.lightIndex[i] = static_cast<int>(m_Tiles[i].lightIndex);
        uniforms.atlasRect[i] = glm::vec4(glm::vec2(GetTileOrigin(i)), glm::vec2(static_cast<float>(GetTileSize()))) /
                                static_cast<float>(m_TileSize * TILES_PER_ROW);
    }
    return uniforms;
}

} // namespace metagfx
