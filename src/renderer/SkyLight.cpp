// ============================================================================
// src/renderer/SkyLight.cpp
// ============================================================================
#include "metagfx/renderer/SkyLight.h"

#include <algorithm>
#include <cmath>

namespace metagfx {

namespace shader {
using namespace glm;

struct SkyMapping {
#include "path/sampling.glsl"
#include "path/sky_mapping.glsl"
};
} // namespace shader

static_assert(sizeof(SkyTexel) == 32, "SkyTexel must match the shaders");

// Every pixel covers the same solid angle, so each new one is the average of the area that it covers
SkyLight SkyLight::Resized(uint32 size) const {
    if (m_Size == 0 || size == 0) return SkyLight(0, {}, m_WorldToLight);
    const double scale = static_cast<double>(m_Size) / size;
    struct Share {
        uint32 pixel;
        double part;
    };
    std::vector<std::vector<Share>> shares(size);  // The same for rows and columns
    for (uint32 i = 0; i < size; ++i) {
        const double start = i * scale, end = start + scale;
        for (uint32 pixel = static_cast<uint32>(start); pixel < m_Size && pixel < end; ++pixel) {
            const double part = std::min(end, pixel + 1.0) - std::max(start, static_cast<double>(pixel));
            if (part > 0.0) shares[i].push_back({ pixel, part / scale });
        }
    }
    std::vector<glm::vec3> pixels;
    pixels.reserve(static_cast<size_t>(size) * size);
    for (const auto& rows : shares) {
        for (const auto& columns : shares) {
            glm::dvec3 sum(0.0);
            for (const Share& row : rows) {
                for (const Share& column : columns) {
                    sum += row.part * column.part * glm::dvec3(m_Texels[static_cast<size_t>(row.pixel) * m_Size + column.pixel].radiance);
                }
            }
            pixels.emplace_back(sum);
        }
    }
    return SkyLight(size, pixels, m_WorldToLight);
}

glm::vec3 SkyLight::GetDirection(const glm::vec2& position) { return shader::SkyMapping{}.skyDirection(position); }

SkyLight::SkyLight(uint32 size, const std::vector<glm::vec3>& pixels, const glm::mat3& worldToLight)
    : m_WorldToLight(worldToLight), m_LightToWorld(glm::inverse(worldToLight)) {
    const size_t count = static_cast<size_t>(size) * size;
    if (count == 0 || pixels.size() < count) return;

    std::vector<glm::vec3> colors(pixels.begin(), pixels.begin() + static_cast<std::ptrdiff_t>(count));
    for (glm::vec3& color : colors) {
        if (!std::isfinite(color.x + color.y + color.z)) color = glm::vec3(0.0f);
        color = glm::max(color, 0.0f);
    }

    // The average brightness of each pixel, which fades into its neighbors
    const auto brightness = [&](uint32 x, uint32 y) {
        return static_cast<double>(glm::dot(colors[static_cast<size_t>(y) * size + x], glm::vec3(0.2126f, 0.7152f, 0.0722f)));
    };
    std::vector<double> weights(count);
    double total = 0.0;
    for (uint32 y = 0; y < size; ++y) {
        for (uint32 x = 0; x < size; ++x) {
            const uint32 xs[] = { x > 0 ? x - 1 : 0, x, std::min(x + 1, size - 1) }, ys[] = { y > 0 ? y - 1 : 0, y, std::min(y + 1, size - 1) };
            constexpr double SHARES[] = { 0.125, 0.75, 0.125 };
            double sum = 0.0;
            for (int j = 0; j < 3; ++j) {
                for (int i = 0; i < 3; ++i) sum += SHARES[i] * SHARES[j] * brightness(xs[i], ys[j]);
            }
            weights[static_cast<size_t>(y) * size + x] = sum;
            total += sum;
        }
    }
    if (!(total > 0.0)) return;

    m_Size = size;
    m_Texels.resize(count);
    std::vector<uint32> below, above;  // Less or more likely than the average
    for (size_t i = 0; i < count; ++i) {
        weights[i] *= static_cast<double>(count) / total;  // 1 = average
        m_Texels[i] = { colors[i], static_cast<float>(weights[i] / (4.0 * 3.14159265358979)), 1.0f, static_cast<uint32>(i), {} };
        (weights[i] < 1.0 ? below : above).push_back(static_cast<uint32>(i));
    }
    // What is left of an unlikely one goes to a likely one (Vose)
    while (!below.empty() && !above.empty()) {
        const uint32 small = below.back(), large = above.back();
        below.pop_back();
        m_Texels[small].threshold = static_cast<float>(weights[small]);
        m_Texels[small].other = large;
        weights[large] -= 1.0 - weights[small];
        if (weights[large] < 1.0) {
            above.pop_back();
            below.push_back(large);
        }
    }
}

} // namespace metagfx
