// ============================================================================
// src/renderer/CameraRays.h
// ============================================================================
#pragma once

#include "metagfx/scene/Camera.h"

#include <glm/glm.hpp>

namespace metagfx {

// Must match camera_rays.glsl
struct CameraRays {
    glm::vec4 start, startPerColumn, startPerRow;
    glm::vec4 offset, offsetPerColumn, offsetPerRow;

    CameraRays() = default;
    CameraRays(const Camera& camera, uint32 width, uint32 height) {
        const Ray corner = camera.GetRay({ 0.0f, 0.0f });
        const Ray right = camera.GetRay({ 1.0f, 0.0f }), down = camera.GetRay({ 0.0f, 1.0f });
        const float columns = static_cast<float>(width), rows = static_cast<float>(height);
        const auto toFarPlane = [](const Ray& ray) { return ray.tMax * ray.direction; };
        start = glm::vec4(corner.origin, 0.0f);
        startPerColumn = glm::vec4((right.origin - corner.origin) / columns, 0.0f);
        startPerRow = glm::vec4((down.origin - corner.origin) / rows, 0.0f);
        offset = glm::vec4(toFarPlane(corner), 0.0f);
        offsetPerColumn = glm::vec4((toFarPlane(right) - toFarPlane(corner)) / columns, 0.0f);
        offsetPerRow = glm::vec4((toFarPlane(down) - toFarPlane(corner)) / rows, 0.0f);
    }
};

} // namespace metagfx
