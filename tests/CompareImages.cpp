// ============================================================================
// tests/CompareImages.cpp
// Compares a rendered image with an approved one: metagfx_compare_images <approved> <rendered>
// Path-traced PFM images are noisy, so they are compared by averages: each pixel of the approved image
// stands for a block of pixels. The largest differences allowed can follow, as shares: <average> <block>
// ============================================================================
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#include <stb_image.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace {

// GPUs round differently, and at an edge that can decide which surface a pixel shows
constexpr int MAX_DIFFERENCE = 8;  // Of 255, in any channel
constexpr double MAX_DIFFERENT_PIXELS = 0.002;  // Of all

constexpr double MAX_AVERAGE_ERROR = 0.01;
constexpr double MAX_BLOCK_ERROR = 0.03;
constexpr double MAX_DIFFERENT_BLOCKS = 0.05;  // Of all

struct HDRImage {
    int width = 0, height = 0;
    std::vector<float> rgb;  // Last row first
};

bool LoadPFM(const char* path, HDRImage& image) {
    FILE* file = std::fopen(path, "rb");
    if (!file) return false;
    float scale = 0.0f;
    bool loaded = std::fscanf(file, "PF %d %d %f", &image.width, &image.height, &scale) == 3 && std::fgetc(file) == '\n' &&
                  scale < 0.0f && image.width > 0 && image.height > 0;
    if (loaded) {
        image.rgb.resize(size_t(3) * image.width * image.height);
        loaded = std::fread(image.rgb.data(), sizeof(float), image.rgb.size(), file) == image.rgb.size();
    }
    std::fclose(file);
    return loaded;
}

int CompareHDR(const char* approvedPath, const char* renderedPath, double maxAverageError, double maxBlockError) {
    HDRImage approved, rendered;
    if (!LoadPFM(approvedPath, approved) || !LoadPFM(renderedPath, rendered)) {
        std::fprintf(stderr, "Could not read %s or %s\n", approvedPath, renderedPath);
        return 2;
    }
    const int block = rendered.width / approved.width;
    if (block < 1 || rendered.width != block * approved.width || rendered.height != block * approved.height) {
        std::printf("FAILED: %dx%d is not a multiple of %dx%d\n", rendered.width, rendered.height, approved.width, approved.height);
        return 1;
    }

    std::array<double, 3> approvedSum{}, renderedSum{};
    std::vector<double> errors;
    for (int y = 0; y < approved.height; ++y) {
        for (int x = 0; x < approved.width; ++x) {
            double difference = 0.0, brightness = 0.0;
            for (size_t channel = 0; channel < 3; ++channel) {
                const double expected = approved.rgb[3 * (size_t(y) * approved.width + x) + channel];
                double actual = 0.0;
                for (int row = y * block; row < (y + 1) * block; ++row) {
                    for (int column = x * block; column < (x + 1) * block; ++column) {
                        actual += rendered.rgb[3 * (size_t(row) * rendered.width + column) + channel];
                    }
                }
                actual /= block * block;
                approvedSum[channel] += expected;
                renderedSum[channel] += actual;
                difference += std::abs(actual - expected);
                brightness += expected;
            }
            errors.push_back(difference / std::max(brightness, 1e-6));
        }
    }

    double averageError = 0.0;
    std::array<double, 3> ratio{};
    for (size_t channel = 0; channel < 3; ++channel) {
        ratio[channel] = renderedSum[channel] / approvedSum[channel];
        averageError = std::max(averageError, std::abs(ratio[channel] - 1.0));
    }
    const auto percentile = errors.begin() + static_cast<std::ptrdiff_t>((1.0 - MAX_DIFFERENT_BLOCKS) * double(errors.size() - 1));
    std::nth_element(errors.begin(), percentile, errors.end());
    const bool passed = averageError <= maxAverageError && *percentile <= maxBlockError;  // False for NaN
    std::printf("%s: the average is %.2f%% %.2f%% %.2f%% of the approved one (at most %.1f%% off), %.0f%% of the blocks differ by "
                "less than %.2f%% (at most %.1f%%)\n", passed ? "ok" : "FAILED", 100.0 * ratio[0], 100.0 * ratio[1], 100.0 * ratio[2],
                100.0 * maxAverageError, 100.0 * (1.0 - MAX_DIFFERENT_BLOCKS), 100.0 * *percentile, 100.0 * maxBlockError);
    return passed ? 0 : 1;
}

} // namespace

int main(int argc, char* argv[]) {
    if (argc != 3 && argc != 5) {
        std::fprintf(stderr, "Usage: metagfx_compare_images <approved.png> <rendered.png>\n"
                             "       metagfx_compare_images <approved.pfm> <rendered.pfm> [<average> <block>]\n");
        return 2;
    }
    if (std::string(argv[1]).ends_with(".pfm")) {
        return CompareHDR(argv[1], argv[2], argc == 5 ? std::atof(argv[3]) : MAX_AVERAGE_ERROR,
                          argc == 5 ? std::atof(argv[4]) : MAX_BLOCK_ERROR);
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
