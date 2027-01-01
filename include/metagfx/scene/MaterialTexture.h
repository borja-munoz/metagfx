// ============================================================================
// include/metagfx/scene/MaterialTexture.h
// A texture of a material, with its pixels for ray tracing
// ============================================================================
#pragma once

#include "metagfx/core/Types.h"

#include <vector>

namespace metagfx {

namespace rhi {
    class GraphicsDevice;
    class Texture;
}

namespace utils {
    struct ImageData;
}

// RGBA, 8 bits per channel, first row first
struct Image {
    uint32 width = 0;
    uint32 height = 0;
    bool srgb = false;  // Colors are stored in sRGB. Otherwise all channels are linear.
    std::vector<uint8> pixels;
};

struct MaterialTexture {
    Ref<rhi::Texture> gpu;
    Ref<const Image> image;

    explicit operator bool() const { return gpu != nullptr; }
};

// Copies the pixels, which need four channels. Empty if there are none.
MaterialTexture CreateMaterialTexture(rhi::GraphicsDevice* device, const utils::ImageData& data, bool srgb);

} // namespace metagfx
