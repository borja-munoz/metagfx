// ============================================================================
// tests/CompareImages.cpp
// Compares a rendered image with an approved one: metagfx_compare_images <approved> <rendered>
// ============================================================================
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#include <stb_image.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>

namespace {

// GPUs round differently, and at an edge that can decide which surface a pixel shows
constexpr int MAX_DIFFERENCE = 8;  // Of 255, in any channel
constexpr double MAX_DIFFERENT_PIXELS = 0.002;  // Of all

} // namespace

int main(int argc, char* argv[]) {
    if (argc != 3) {
        std::fprintf(stderr, "Usage: metagfx_compare_images <approved.png> <rendered.png>\n");
        return 2;
    }

    int width[2] = {}, height[2] = {};
    unsigned char* pixels[2] = {};
    for (int i = 0; i < 2; ++i) {
        pixels[i] = stbi_load(argv[i + 1], &width[i], &height[i], nullptr, 3);
        if (!pixels[i]) {
            std::fprintf(stderr, "Could not read %s: %s\n", argv[i + 1], stbi_failure_reason());
            return 2;
        }
    }
    if (width[0] != width[1] || height[0] != height[1]) {
        std::printf("FAILED: %dx%d instead of %dx%d\n", width[1], height[1], width[0], height[0]);
        return 1;
    }

    const size_t count = static_cast<size_t>(width[0]) * height[0];
    size_t different = 0;
    int largest = 0;
    for (size_t i = 0; i < count; ++i) {
        int difference = 0;
        for (size_t c = 3 * i; c < 3 * i + 3; ++c) difference = std::max(difference, std::abs(pixels[0][c] - pixels[1][c]));
        if (difference > MAX_DIFFERENCE) ++different;
        largest = std::max(largest, difference);
    }
    stbi_image_free(pixels[0]);
    stbi_image_free(pixels[1]);

    const double share = static_cast<double>(different) / static_cast<double>(count);
    const bool passed = share <= MAX_DIFFERENT_PIXELS;
    std::printf("%s: %zu of %zu pixels differ by more than %d (%.3f%%, at most %.1f%%), the largest by %d\n",
                passed ? "ok" : "FAILED", different, count, MAX_DIFFERENCE, 100.0 * share, 100.0 * MAX_DIFFERENT_PIXELS, largest);
    return passed ? 0 : 1;
}
