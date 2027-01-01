// ============================================================================
// src/scene/MaterialTexture.cpp
// ============================================================================
#include "metagfx/scene/MaterialTexture.h"

#include "metagfx/utils/TextureUtils.h"

namespace metagfx {

MaterialTexture CreateMaterialTexture(rhi::GraphicsDevice* device, const utils::ImageData& data, bool srgb) {
    if (!data.pixels || data.channels != 4) return {};

    auto image = CreateRef<Image>();
    image->width = data.width;
    image->height = data.height;
    image->srgb = srgb;
    image->pixels.assign(data.pixels, data.pixels + 4ull * data.width * data.height);
    return { utils::CreateTextureFromImage(device, data, srgb ? rhi::Format::R8G8B8A8_SRGB : rhi::Format::R8G8B8A8_UNORM),
             image };
}

} // namespace metagfx
