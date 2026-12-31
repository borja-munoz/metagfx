// ============================================================================
// include/metagfx/scene/ShadowMap.h
// ============================================================================
#pragma once

#include "metagfx/core/Types.h"
#include "metagfx/rhi/GraphicsDevice.h"
#include "metagfx/rhi/Sampler.h"
#include "metagfx/rhi/Texture.h"
#include "metagfx/scene/Light.h"
#include <glm/glm.hpp>
#include <memory>
#include <vector>

namespace metagfx {

class Model;

// Part of the scene that the shadow maps should cover
struct ShadowBounds {
    glm::vec3 center{ 0.0f };
    float radius = 0.0f;       // Sphere the maps are fitted to
    float depthRadius = 0.0f;  // Sphere that also holds the casters outside the fit
};

// Leaves meshes that dwarf the rest of the model (a ground plane around a building, say) out
// of the fit, since covering them would leave the actual content with a handful of texels.
ShadowBounds FitShadowBounds(const Model& model);

// Shadow lookup data for the model shader (std140, must match ShadowUBO in model.frag)
struct ShadowUniforms {
    glm::mat4 lightSpace[4];  // World space -> tile clip space
    glm::vec4 atlasRect[4];   // xy = offset, zw = size, in atlas UVs
    glm::ivec4 lightIndex;    // Light drawn in each tile, -1 = unused
    float bias;               // World-space distance
    int32 debugTile;          // Tile shown by the debug modes, or light with ray-traced shadows, -1 = all
    float padding[2];
};
static_assert(sizeof(ShadowUniforms) == 352, "Must match ShadowUBO in model.frag");

// Depth atlas shared by up to four shadow-casting lights, one tile each. A single light gets
// the whole atlas.
// Directional and spot lights are supported; point lights would need six views.
class ShadowMap {
public:
    static constexpr uint32 MAX_TILES = 4;
    static constexpr uint32 TILES_PER_ROW = 2;

    struct Tile {
        uint32 lightIndex;     // Index into the scene's lights
        glm::mat4 lightSpace;  // Lookup matrix: uv = ndc.xy * 0.5 + 0.5 on every backend
    };

    ShadowMap(Ref<rhi::GraphicsDevice> device, uint32 tileSize);

    static bool CanCastShadows(const Light& light);

    // Gives a tile to the first MAX_TILES eligible lights, in scene order, and fits their
    // projections to the bounds
    void Update(const std::vector<std::unique_ptr<Light>>& lights, const ShadowBounds& bounds);

    const std::vector<Tile>& GetTiles() const { return m_Tiles; }
    int FindTile(uint32 lightIndex) const;  // -1 if the light has none

    // Pixel rectangle of a tile, for the depth pass viewport
    glm::uvec2 GetTileOrigin(uint32 tile) const;
    uint32 GetTileSize() const { return m_Tiles.size() == 1 ? m_TileSize * TILES_PER_ROW : m_TileSize; }

    // World space -> clip space for rendering the depth pass. Flips Y on backends whose
    // NDC points up, so a tile's contents match Vulkan's.
    glm::mat4 GetDepthPassMatrix(uint32 tile) const;

    ShadowUniforms GetUniforms(float bias, int debugTile) const;

    Ref<rhi::Texture> GetDepthTexture() const { return m_DepthTexture; }
    Ref<rhi::Sampler> GetSampler() const { return m_Sampler; }

private:
    Ref<rhi::GraphicsDevice> m_Device;
    Ref<rhi::Texture> m_DepthTexture;
    Ref<rhi::Sampler> m_Sampler;  // Comparison sampler for PCF
    uint32 m_TileSize;  // With more than one light
    std::vector<Tile> m_Tiles;
};

} // namespace metagfx
