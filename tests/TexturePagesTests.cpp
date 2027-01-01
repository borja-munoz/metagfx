// ============================================================================
// tests/TexturePagesTests.cpp
// Packing of textures onto pages
// ============================================================================
#include "Test.h"
#include "TestUtils.h"

#include "metagfx/renderer/TexturePages.h"

#include <algorithm>

using namespace metagfx;
using namespace metagfx::test;

namespace {

Image RandomImage(Random& random, glm::uvec2 size) {
    Image image;
    image.width = size.x;
    image.height = size.y;
    for (uint32 i = 0; i < 4 * size.x * size.y; ++i) image.pixels.push_back(static_cast<uint8>(random.Float(0.0f, 255.9f)));
    return image;
}

// Every image with its border has to be in the texels of its page, so nothing overlaps
void CheckPages(const std::vector<Image>& images, const TexturePacking& packing) {
    std::vector<const Image*> pointers;
    uint64 area = 0;
    for (const Image& image : images) pointers.push_back(&image);
    const std::vector<uint8> texels = FillTexturePages(packing, pointers);
    CHECK(texels.size() == 4ull * packing.pageSize.x * packing.pageSize.y * packing.pages);

    uint32 wrong = 0;
    for (size_t i = 0; i < images.size(); ++i) {
        const Image& image = images[i];
        const TexturePlacement& placement = packing.placements[i];
        CHECK(placement.page < packing.pages);
        CHECK(placement.size == glm::uvec2(image.width, image.height));
        CHECK(placement.offset.x >= 1 && placement.offset.x + image.width + 1 <= packing.pageSize.x);
        CHECK(placement.offset.y >= 1 && placement.offset.y + image.height + 1 <= packing.pageSize.y);
        area += 4ull * (image.width + 2) * (image.height + 2);
        for (uint32 y = 0; y < image.height + 2; ++y) {
            for (uint32 x = 0; x < image.width + 2; ++x) {
                const size_t source = (y + image.height - 1) % image.height * image.width + (x + image.width - 1) % image.width;
                const size_t target = (size_t(placement.page) * packing.pageSize.y + placement.offset.y - 1 + y) *
                                      packing.pageSize.x + placement.offset.x - 1 + x;
                wrong += !std::equal(&image.pixels[4 * source], &image.pixels[4 * source] + 4, &texels[4 * target]);
            }
        }
    }
    CHECK(wrong == 0);
    CHECK(area <= texels.size());
}

} // namespace

TEST(TexturePages_Packing) {
    Random random;
    for (const int count : { 1, 2, 10, 100 }) {
        std::vector<Image> images;
        std::vector<glm::uvec2> sizes;
        for (int i = 0; i < count; ++i) {
            sizes.push_back(glm::uvec2(random.Vec3(1.0f, 70.0f)));
            images.push_back(RandomImage(random, sizes.back()));
        }
        TexturePacking packing;
        CHECK(PackTextures(sizes, 4096, packing));
        CheckPages(images, packing);
    }
}

TEST(TexturePages_Limits) {
    TexturePacking packing;
    CHECK(PackTextures({}, 4096, packing) && packing.pages == 0);
    CHECK(PackTextures({ { 62, 10 } }, 64, packing) && packing.pageSize == glm::uvec2(64, 12));
    CHECK(!PackTextures({ { 63, 10 } }, 64, packing));
    CHECK(!PackTextures({ { 0, 10 } }, 64, packing));

    // Pages grow if there would be too many
    const std::vector<glm::uvec2> many(1000, { 30, 30 });
    CHECK(PackTextures(many, 4096, packing) && packing.pages <= MAX_TEXTURE_PAGES);
    CHECK(!PackTextures(many, 32, packing));
}
