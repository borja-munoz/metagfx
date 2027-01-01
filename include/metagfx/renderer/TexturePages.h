// ============================================================================
// include/metagfx/renderer/TexturePages.h
// Images of any size side by side on the layers of two texture arrays, so that
// a shader can read all textures of a model through two bindings
// ============================================================================
#pragma once

#include "metagfx/core/Types.h"
#include "metagfx/scene/MaterialTexture.h"

#include <glm/glm.hpp>
#include <map>
#include <memory>
#include <vector>

namespace metagfx {

namespace rhi {
class GraphicsDevice;
class Sampler;
class Texture;
}

// Around each image, a border of this many texels repeats the opposite edge, so that the GPU can
// filter across the edges of a repeated texture
constexpr uint32 TEXTURE_PAGE_BORDER = 1;
constexpr uint32 MAX_TEXTURE_PAGES = 256;  // Every API allows this many layers

struct TexturePlacement {
    uint32 page = 0;
    glm::uvec2 offset{ 0 };  // Of the first texel, inside the border
    glm::uvec2 size{ 0 };
};

struct TexturePacking {
    glm::uvec2 pageSize{ 0 };
    uint32 pages = 0;
    std::vector<TexturePlacement> placements;  // Of each image
};

// Pages are as small as the largest image allows. Returns false if an image does not fit on a page
// of maxPageSize, or if there are too many.
bool PackTextures(const std::vector<glm::uvec2>& sizes, uint32 maxPageSize, TexturePacking& packing);

// The texels of all pages, with the borders
std::vector<uint8> FillTexturePages(const TexturePacking& packing, const std::vector<const Image*>& images);

class TexturePages {
public:
    // Images can be repeated. Those that are too large for the device are reduced. Null if it is not possible.
    static std::unique_ptr<TexturePages> Create(rhi::GraphicsDevice& device, const std::vector<const Image*>& images);

    // Null if the image was not given to Create()
    const TexturePlacement* Find(const Image* image) const;

    // Never null, so that shaders can always bind them
    const Ref<rhi::Texture>& GetColorPages() const { return m_Color; }   // sRGB images
    const Ref<rhi::Texture>& GetLinearPages() const { return m_Linear; }  // All others
    const Ref<rhi::Sampler>& GetSampler() const { return m_Sampler; }

    uint64 GetMemory() const { return m_Memory; }  // Bytes on the GPU

private:
    TexturePages() = default;

    std::map<const Image*, TexturePlacement> m_Placements;
    Ref<rhi::Texture> m_Color, m_Linear;
    Ref<rhi::Sampler> m_Sampler;
    uint64 m_Memory = 0;
};

} // namespace metagfx
