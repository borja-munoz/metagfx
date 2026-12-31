// ============================================================================
// tests/CameraTests.cpp
// ============================================================================
#include "Test.h"

#include "metagfx/scene/Camera.h"

#include <cmath>

using namespace metagfx;

namespace {

constexpr float SCREEN[] = { 0.0f, 0.13f, 0.5f, 0.82f, 1.0f };

void CheckRays(const Camera& camera, bool flipY) {
    const glm::mat4 matrix = camera.GetViewProjectionMatrix();
    for (float x : SCREEN) {
        for (float y : SCREEN) {
            const Ray ray = camera.GetRay({ x, y });
            for (float fraction : { 0.0f, 0.1f, 0.5f, 1.0f }) {
                // Where the GPU draws the point
                const glm::vec4 clip = matrix * glm::vec4(ray.At(fraction * ray.tMax), 1.0f);
                const glm::vec3 ndc = glm::vec3(clip) / clip.w;
                CHECK(std::abs(ndc.x - (2.0f * x - 1.0f)) < 1e-3f);
                CHECK(std::abs(ndc.y - (flipY ? 2.0f * y - 1.0f : 1.0f - 2.0f * y)) < 1e-3f);
                if (fraction == 0.0f) CHECK(std::abs(ndc.z) < 1e-3f);
                if (fraction == 1.0f) CHECK(std::abs(ndc.z - 1.0f) < 1e-3f);
            }
            const auto screen = camera.ToScreen(ray.At(0.5f * ray.tMax));
            CHECK(screen.has_value());
            if (screen) CHECK(glm::distance(*screen, glm::vec2(x, y)) < 1e-3f);
        }
    }
}

} // namespace

TEST(Camera_RaysMatchProjection) {
    for (bool flipY : { true, false }) {
        Camera camera(50.0f, 1.6f, 0.1f, 100.0f, flipY);
        camera.SetPosition({ 3.0f, 2.0f, 5.0f });
        camera.LookAt({ -1.0f, 0.5f, 0.0f });
        CheckRays(camera, flipY);
        camera.SetAspectRatio(0.7f);
        CheckRays(camera, flipY);
        camera.SetOrthographic(-3.0f, 2.0f, -1.0f, 4.0f, 0.5f, 20.0f);
        CheckRays(camera, flipY);
    }
}

TEST(Camera_ScreenStartsAtTopLeft) {
    for (bool flipY : { true, false }) {
        Camera camera(60.0f, 1.0f, 0.1f, 100.0f, flipY);
        camera.SetPosition(glm::vec3(0.0f));
        camera.LookAt({ 0.0f, 0.0f, -1.0f });
        const Ray ray = camera.GetRay({ 0.0f, 0.0f });
        CHECK(ray.direction.x < -0.1f);
        CHECK(ray.direction.y > 0.1f);
        CHECK(ray.direction.z < -0.1f);
    }
}

TEST(Camera_PointsOutsideDepthRange) {
    Camera camera(60.0f, 1.0f, 0.1f, 100.0f, true);
    camera.SetPosition(glm::vec3(0.0f));
    camera.LookAt({ 0.0f, 0.0f, -1.0f });
    CHECK(camera.ToScreen({ 0.0f, 0.0f, -5.0f }).has_value());
    CHECK(!camera.ToScreen({ 0.0f, 0.0f, 5.0f }).has_value());
    CHECK(!camera.ToScreen({ 0.0f, 0.0f, 0.0f }).has_value());
    CHECK(!camera.ToScreen({ 0.0f, 0.0f, -200.0f }).has_value());
}
