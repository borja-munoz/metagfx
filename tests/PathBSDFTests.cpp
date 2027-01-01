// ============================================================================
// tests/PathBSDFTests.cpp
// What must be true for any material of the path tracer
// ============================================================================
#include "Test.h"
#include "TestUtils.h"
#include "metagfx/core/Types.h"

#include <cmath>
#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>

using namespace metagfx;
using namespace metagfx::test;

namespace {

namespace shader {
using namespace glm;

struct Materials {
    struct Surface {
        vec3 normal;
        vec3 geometricNormal;
        vec3 albedo;
        float roughness;
        float metallic;
        float specular;
        bool mirror = false;
        bool glass = false;
        float eta = 1.5f;
        bool thin = false;
        bool outside = true;
    };

#include "../src/renderer/path/sampling.glsl"
#include "../src/renderer/path/bsdf.glsl"
};
} // namespace shader

using Surface = shader::Materials::Surface;

// The same one in a tilted position, since nothing may depend on it
const glm::vec3 NORMAL = glm::normalize(glm::vec3(0.3f, -0.5f, -0.8f));

template <typename Function>
void ForEachMaterial(const glm::vec3& albedo, Function&& check) {
    for (const float roughness : { 0.04f, 0.1f, 0.3f, 0.6f, 1.0f }) {
        for (const float metallic : { 0.0f, 0.4f, 1.0f }) {
            for (const float specular : { 0.0f, 0.5f, 1.0f }) {
                for (const float cosine : { 1.0f, 0.7f, 0.3f, 0.05f }) {
                    const Surface surface{ NORMAL, NORMAL, albedo, roughness, metallic, specular };
                    const glm::vec3 inNormalSpace(std::sqrt(1.0f - cosine * cosine), 0.0f, cosine);
                    check(surface, glm::normalize(shader::Materials{}.fromNormalSpace(inNormalSpace, NORMAL)), cosine);
                }
            }
        }
    }
}

} // namespace

// Directions come as often as their density says: the average of a function over the sampled directions, divided by the
// density, is its integral. Here it is calculated with small steps,
// smaller around the reflected direction, where the highlights are narrow when seen from the side.
TEST(PathBSDF_SamplingMatchesDensity) {
    shader::Materials m;
    ForEachMaterial(glm::vec3(0.8f, 0.4f, 0.1f), [&](const Surface& surface, const glm::vec3& toViewer, float) {
        if (surface.roughness < 0.3f) return;  // The steps would be too large for their highlights
        constexpr int STEPS = 300;
        glm::dvec3 integral(0.0), sampled(0.0);
        double densities = 0.0, sampledShare = 0.0;
        for (int i = 0; i < STEPS; ++i) {
            for (int j = 0; j < STEPS; ++j) {
                const float tilt = glm::half_pi<float>() * (i + 0.5f) / STEPS, side = 2.0f * (j + 0.5f) / STEPS - 1.0f;
                const float angle = glm::pi<float>() * (1.0f + side * side * side);
                const float z = std::cos(tilt), radius = std::sin(tilt);
                const glm::vec3 toLight = glm::normalize(m.fromNormalSpace(glm::vec3(radius * std::cos(angle), radius * std::sin(angle), z), NORMAL));
                float density;
                const glm::vec3 reflected = m.evaluateSurface(surface, toViewer, toLight, density);
                const double solidAngle = 3.0 * side * side * glm::pi<double>() * glm::pi<double>() * radius / (STEPS * STEPS);
                integral += glm::dvec3(reflected) * solidAngle * (1.0 + toLight.x);  // Uneven, to notice wrong directions
                densities += density * solidAngle;
            }
        }
        constexpr int SAMPLES = 100000;
        glm::uint state = 1;
        for (int i = 0; i < SAMPLES; ++i) {
            glm::vec3 toLight, weight;
            float density;
            if (!m.sampleSurface(surface, toViewer, state, toLight, weight, density)) continue;
            sampled += glm::dvec3(weight) * (1.0 + toLight.x) / double(SAMPLES);
            sampledShare += 1.0 / SAMPLES;
        }
        CHECK(glm::all(glm::lessThan(glm::abs(sampled - integral), glm::dvec3(0.01))));
        CHECK(std::abs(densities - sampledShare) < 0.01);
        CHECK(densities < 1.005);
    });
}

// No surface reflects more light than it receives, and smooth white ones reflect all of it
TEST(PathBSDF_Energy) {
    shader::Materials m;
    ForEachMaterial(glm::vec3(1.0f), [&](const Surface& surface, const glm::vec3& toViewer, float cosine) {
        constexpr int SAMPLES = 20000;
        double sum = 0.0;
        glm::uint state = 7;
        for (int i = 0; i < SAMPLES; ++i) {
            glm::vec3 toLight, weight;
            float density;
            if (m.sampleSurface(surface, toViewer, state, toLight, weight, density)) sum += weight.y / double(SAMPLES);
        }
        CHECK(sum < 1.02);
        if (surface.roughness <= 0.1f) CHECK(sum > 0.95);
        // Rough metal loses the light that bounces between its microfacets. At the front, what is left is known exactly.
        if (surface.roughness == 1.0f && surface.metallic == 1.0f && cosine == 1.0f) CHECK(std::abs(sum - (1.0 - std::log(2.0))) < 0.01);
    });
}

// Light can go both ways
TEST(PathBSDF_Reciprocity) {
    shader::Materials m;
    Random random;
    ForEachMaterial(glm::vec3(0.8f, 0.4f, 0.1f), [&](const Surface& surface, const glm::vec3& toViewer, float cosToViewer) {
        for (int i = 0; i < 100; ++i) {
            const glm::vec3 toLight = glm::normalize(NORMAL + 0.99f * glm::normalize(random.Vec3(-1.0f, 1.0f)));
            const float cosToLight = glm::dot(NORMAL, toLight);
            float density;
            const glm::vec3 there = m.evaluateSurface(surface, toViewer, toLight, density) / cosToLight;
            const glm::vec3 back = m.evaluateSurface(surface, toLight, toViewer, density) / cosToViewer;
            CHECK(glm::all(glm::lessThanEqual(glm::abs(there - back), 1e-3f * glm::max(there, back) + 1e-6f)));
        }
    });
}

// Rough glass neither makes light nor loses much, and bends it as Snell's law says
TEST(PathBSDF_Glass) {
    shader::Materials m;
    for (const float roughness : { 0.04f, 0.3f, 0.6f }) {
        for (const bool outside : { true, false }) {
            for (const float cosine : { 1.0f, 0.8f, 0.3f }) {
                Surface surface{ NORMAL, NORMAL, glm::vec3(1.0f), roughness, 0.0f, 1.0f };
                surface.glass = true;
                surface.outside = outside;
                const float sine = std::sqrt(1.0f - cosine * cosine);
                const glm::vec3 side = m.fromNormalSpace(glm::vec3(1.0f, 0.0f, 0.0f), NORMAL);
                const glm::vec3 toViewer = glm::normalize(cosine * NORMAL + sine * side);
                constexpr int SAMPLES = 20000;
                glm::uint state = 3;
                double sum = 0.0, reflected = 0.0;
                for (int i = 0; i < SAMPLES; ++i) {
                    glm::vec3 weight;
                    float scale;
                    const glm::vec3 direction = m.sampleGlass(surface, toViewer, state, weight, scale);
                    CHECK(std::abs(glm::length(direction) - 1.0f) < 1e-4f);
                    sum += weight.x / double(SAMPLES);
                    if (scale == 1.0f) reflected += 1.0 / SAMPLES;
                    else if (roughness == 0.04f) {
                        const float expected = -sine * (outside ? 1.0f / 1.5f : 1.5f);
                        CHECK(std::abs(glm::dot(direction, side) - expected) < 1e-3f);
                        CHECK(std::abs(scale - (outside ? 1.0f / 2.25f : 2.25f)) < 1e-4f);
                    }
                }
                CHECK(sum < 1.0001);
                CHECK(sum > (roughness == 0.04f ? 0.9999 : 0.75));  // Rough surfaces lose light between their microfacets
                if (roughness == 0.04f) CHECK(std::abs(reflected - m.glassFresnel(cosine, outside ? 1.5f : 1.0f / 1.5f)) < 0.01);
            }
        }
    }
    CHECK(std::abs(m.glassFresnel(1.0f, 1.5f) - 0.04f) < 1e-5f);
    CHECK(m.glassFresnel(0.3f, 1.0f / 1.5f) == 1.0f);
}
