// ============================================================================
// src/renderer/TexturePages.cpp
// ============================================================================
#include "metagfx/renderer/TexturePages.h"

#include "metagfx/core/Logger.h"
#include "metagfx/rhi/GraphicsDevice.h"
#include "metagfx/rhi/Sampler.h"
#include "metagfx/rhi/Texture.h"

#include <algorithm>
#include <cstring>
#include <numeric>
#include <set>

namespace metagfx {

using namespace rhi;

namespace {

constexpr uint32 BORDERS = 2 * TEXTURE_PAGE_BORDER;  // On both sides
constexpr uint32 CHANNELS = 4;

// Rows of images, the tallest ones first
void PackShelves(const std::vector<glm::uvec2>& sizes, TexturePacking& packing) {
    std::vector<size_t> order(sizes.size());
    std::iota(order.begin(), order.end(), size_t(0));
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) {
        return sizes[a].y != sizes[b].y ? sizes[a].y > sizes[b].y : sizes[a].x > sizes[b].x;
    });

    struct Shelf { uint32 page, y, height, used; };
    std::vector<Shelf> shelves;
    std::vector<uint32> pageHeights;  // Used so far
    for (const size_t index : order) {
        const glm::uvec2 size = sizes[index] + BORDERS;
        auto shelf = std::find_if(shelves.begin(), shelves.end(), [&](const Shelf& candidate) {
            return candidate.height >= size.y && candidate.used + size.x <= packing.pageSize.x;
        });
        if (shelf == shelves.end()) {
            auto page = std::find_if(pageHeights.begin(), pageHeights.end(), [&](uint32 height) {
                return height + size.y <= packing.pageSize.y;
            });
            if (page == pageHeights.end()) page = pageHeights.insert(page, 0);
            shelves.push_back({ static_cast<uint32>(page - pageHeights.begin()), *page, size.y, 0 });
            *page += size.y;
            shelf = shelves.end() - 1;
        }
        packing.placements[index] = { shelf->page, glm::uvec2(shelf->used, shelf->y) + TEXTURE_PAGE_BORDER, sizes[index] };
        shelf->used += size.x;
    }
    packing.pages = static_cast<uint32>(pageHeights.size());
}

// The average of 2x2 texels each
Image Halve(const Image& image) {
    Image half;
    half.width = std::max(image.width / 2, 1u);
    half.height = std::max(image.height / 2, 1u);
    half.srgb = image.srgb;
    half.pixels.reserve(size_t(CHANNELS) * half.width * half.height);
    for (uint32 y = 0; y < half.height; ++y) {
        for (uint32 x = 0; x < half.width; ++x) {
            for (uint32 channel = 0; channel < CHANNELS; ++channel) {
                uint32 sum = 2;  // To round
                for (uint32 i = 0; i < 4; ++i) {
                    const size_t column = std::min(2 * x + i % 2, image.width - 1);
                    const size_t row = std::min(2 * y + i / 2, image.height - 1);
                    sum += image.pixels[CHANNELS * (row * image.width + column) + channel];
                }
                half.pixels.push_back(static_cast<uint8>(sum / 4));
            }
        }
    }
    return half;
}

} // namespace

bool PackTextures(const std::vector<glm::uvec2>& sizes, uint32 maxPageSize, TexturePacking& packing) {
    packing = {};
    packing.placements.resize(sizes.size());
    if (sizes.empty()) return true;
    for (const glm::uvec2& size : sizes) {
        if (size.x == 0 || size.y == 0 || std::max(size.x, size.y) > maxPageSize - BORDERS) return false;
        packing.pageSize = glm::max(packing.pageSize, size + BORDERS);
    }

    while (true) {
        PackShelves(sizes, packing);
        if (packing.pages <= MAX_TEXTURE_PAGES) return true;
        if (std::min(packing.pageSize.x, packing.pageSize.y) >= maxPageSize) return false;
        uint32& shorter = packing.pageSize.x < packing.pageSize.y ? packing.pageSize.x : packing.pageSize.y;
        shorter = std::min(2 * shorter, maxPageSize);
    }
}

std::vector<uint8> FillTexturePages(const TexturePacking& packing, const std::vector<const Image*>& images) {
    const size_t rowSize = size_t(CHANNELS) * packing.pageSize.x, pageSize = rowSize * packing.pageSize.y;
    std::vector<uint8> texels(pageSize * packing.pages);
    for (size_t i = 0; i < images.size(); ++i) {
        const Image& image = *images[i];
        const TexturePlacement& placement = packing.placements[i];
        const size_t imageRow = size_t(CHANNELS) * image.width, border = size_t(CHANNELS) * TEXTURE_PAGE_BORDER;
        for (uint32 y = 0; y < image.height + BORDERS; ++y) {
            const uint32 sourceY = (y + image.height - TEXTURE_PAGE_BORDER) % image.height;
            const uint8* source = image.pixels.data() + imageRow * sourceY;
            uint8* target = texels.data() + pageSize * placement.page +
                            rowSize * (placement.offset.y - TEXTURE_PAGE_BORDER + y) + size_t(CHANNELS) * placement.offset.x;
            std::memcpy(target - border, source + imageRow - border, border);
            std::memcpy(target, source, imageRow);
            std::memcpy(target + imageRow, source, border);
        }
    }
    return texels;
}

std::unique_ptr<TexturePages> TexturePages::Create(GraphicsDevice& device, const std::vector<const Image*>& images) {
    std::unique_ptr<TexturePages> pages(new TexturePages());
    const uint32 maxSize = device.GetDeviceInfo().maxTextureSize;

    for (const bool srgb : { true, false }) {
        std::vector<const Image*> originals, used;
        std::vector<std::unique_ptr<Image>> reduced;
        std::vector<glm::uvec2> sizes;
        std::set<const Image*> seen;
        for (const Image* image : images) {
            if (!image || image->srgb != srgb || !seen.insert(image).second) continue;
            originals.push_back(image);
            while (std::max(image->width, image->height) > maxSize - BORDERS) {
                reduced.push_back(std::make_unique<Image>(Halve(*image)));
                image = reduced.back().get();
            }
            if (image != originals.back()) {
                METAGFX_WARN << "Ray tracing: reduced a texture to " << image->width << "x" << image->height
                             << " to fit on a page";
            }
            used.push_back(image);
            sizes.push_back({ image->width, image->height });
        }

        TexturePacking packing;
        if (!PackTextures(sizes, maxSize, packing)) {
            METAGFX_ERROR << "Ray tracing: the textures need more than " << MAX_TEXTURE_PAGES << " pages";
            return nullptr;
        }
        for (size_t i = 0; i < originals.size(); ++i) pages->m_Placements[originals[i]] = packing.placements[i];

        std::vector<uint8> texels = FillTexturePages(packing, used);
        if (used.empty()) {
            packing.pageSize = { 1, 1 };
            packing.pages = 1;
            texels.assign(CHANNELS, 255);
        }
        TextureDesc desc{};
        desc.type = TextureType::Texture2DArray;
        desc.width = packing.pageSize.x;
        desc.height = packing.pageSize.y;
        desc.arrayLayers = packing.pages;
        desc.format = srgb ? Format::R8G8B8A8_SRGB : Format::R8G8B8A8_UNORM;
        desc.usage = TextureUsage::Sampled;
        desc.debugName = srgb ? "Ray tracing color textures" : "Ray tracing linear textures";
        Ref<Texture>& texture = srgb ? pages->m_Color : pages->m_Linear;
        texture = device.CreateTexture(desc);
        if (!texture) return nullptr;
        texture->UploadData(texels.data(), texels.size());
        pages->m_Memory += texels.size();
    }

    SamplerDesc desc{};
    desc.minFilter = Filter::Linear;
    desc.magFilter = Filter::Linear;
    desc.addressModeU = SamplerAddressMode::ClampToEdge;
    desc.addressModeV = SamplerAddressMode::ClampToEdge;
    desc.addressModeW = SamplerAddressMode::ClampToEdge;
    pages->m_Sampler = device.CreateSampler(desc);
    return pages;
}

const TexturePlacement* TexturePages::Find(const Image* image) const {
    const auto it = m_Placements.find(image);
    return it == m_Placements.end() ? nullptr : &it->second;
}

} // namespace metagfx
