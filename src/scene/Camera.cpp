// ============================================================================
// src/scene/Camera.cpp
// ============================================================================
#include "metagfx/scene/Camera.h"
#include <SDL3/SDL.h>

namespace metagfx {

Camera::Camera(float fov, float aspectRatio, float nearPlane, float farPlane, bool flipY)
    : m_FlipY(flipY)
    , m_FOV(fov), m_AspectRatio(aspectRatio), m_NearPlane(nearPlane), m_FarPlane(farPlane) {

    SetPerspective(fov, aspectRatio, nearPlane, farPlane);
    UpdateVectors();
    UpdateViewMatrix();
}

void Camera::SetPerspective(float fov, float aspectRatio, float nearPlane, float farPlane) {
    m_ProjectionType = CameraProjection::Perspective;
    m_FOV = fov;
    m_AspectRatio = aspectRatio;
    m_NearPlane = nearPlane;
    m_FarPlane = farPlane;

    m_ProjectionMatrix = glm::perspective(glm::radians(fov), aspectRatio, nearPlane, farPlane);

    // GLM was originally designed for OpenGL, where the Y coordinate of the clip coordinates is inverted
    // Vulkan and Metal use Y-down NDC, so we flip the Y axis
    // WebGPU uses Y-up NDC (like OpenGL), so we don't flip
    if (m_FlipY) {
        m_ProjectionMatrix[1][1] *= -1;
    }
}

void Camera::SetOrthographic(float left, float right, float bottom, float top,
                            float nearPlane, float farPlane) {
    m_ProjectionType = CameraProjection::Orthographic;
    m_OrthoLeft = left;
    m_OrthoRight = right;
    m_OrthoBottom = bottom;
    m_OrthoTop = top;
    m_NearPlane = nearPlane;
    m_FarPlane = farPlane;

    m_ProjectionMatrix = glm::ortho(left, right, bottom, top, nearPlane, farPlane);

    // Flip Y for Vulkan and Metal (Y-down NDC), but not for WebGPU (Y-up NDC)
    if (m_FlipY) {
        m_ProjectionMatrix[1][1] *= -1;
    }
}

void Camera::SetAspectRatio(float aspectRatio) {
    m_AspectRatio = aspectRatio;
    if (m_ProjectionType == CameraProjection::Perspective) {
        SetPerspective(m_FOV, m_AspectRatio, m_NearPlane, m_FarPlane);
    }
}

void Camera::SetFlipY(bool flipY) {
    m_FlipY = flipY;
    // Rebuild projection matrix to apply the new flip value
    if (m_ProjectionType == CameraProjection::Perspective) {
        SetPerspective(m_FOV, m_AspectRatio, m_NearPlane, m_FarPlane);
    } else {
        SetOrthographic(m_OrthoLeft, m_OrthoRight, m_OrthoBottom, m_OrthoTop,
                        m_NearPlane, m_FarPlane);
    }
}

Ray Camera::GetRay(const glm::vec2& screen) const {
    const double x = 2.0 * screen.x - 1.0;
    const double y = m_FlipY ? 2.0 * screen.y - 1.0 : 1.0 - 2.0 * screen.y;

    // The GPU clips depth to 0..1, whatever range the projection matrix was made for
    const glm::dmat4 toWorld = glm::inverse(glm::dmat4(m_ProjectionMatrix) * glm::dmat4(m_ViewMatrix));
    const glm::dvec4 nearPoint = toWorld * glm::dvec4(x, y, 0.0, 1.0);
    const glm::dvec4 farPoint = toWorld * glm::dvec4(x, y, 1.0, 1.0);
    const glm::dvec3 start = glm::dvec3(nearPoint) / nearPoint.w;
    const glm::dvec3 offset = glm::dvec3(farPoint) / farPoint.w - start;
    const double length = glm::length(offset);

    Ray ray;
    ray.origin = glm::vec3(start);
    ray.direction = glm::vec3(offset / length);
    ray.tMax = static_cast<float>(length);
    return ray;
}

std::optional<glm::vec2> Camera::ToScreen(const glm::vec3& point) const {
    const glm::vec4 clip = GetViewProjectionMatrix() * glm::vec4(point, 1.0f);
    if (clip.w <= 0.0f || clip.z < 0.0f || clip.z > clip.w) return std::nullopt;

    const glm::vec2 ndc = glm::vec2(clip) / clip.w;
    return glm::vec2(0.5f + 0.5f * ndc.x, m_FlipY ? 0.5f + 0.5f * ndc.y : 0.5f - 0.5f * ndc.y);
}

void Camera::SetPosition(const glm::vec3& position) {
    m_Position = position;
    UpdateViewMatrix();
}

void Camera::SetRotation(float pitch, float yaw, float roll) {
    m_Pitch = pitch;
    m_Yaw = yaw;
    m_Roll = roll;
    UpdateVectors();
    UpdateViewMatrix();
}

void Camera::LookAt(const glm::vec3& target, const glm::vec3& up) {
    m_ViewMatrix = glm::lookAt(m_Position, target, up);
    
    // Update front vector from view matrix
    m_Front = glm::normalize(target - m_Position);
    m_Right = glm::normalize(glm::cross(m_Front, up));
    m_Up = glm::normalize(glm::cross(m_Right, m_Front));
}

void Camera::Move(const glm::vec3& delta) {
    m_Position += delta;
    UpdateViewMatrix();
}

void Camera::Rotate(float deltaPitch, float deltaYaw) {
    m_Pitch += deltaPitch;
    m_Yaw += deltaYaw;
    
    // Constrain pitch
    if (m_Pitch > 89.0f)
        m_Pitch = 89.0f;
    if (m_Pitch < -89.0f)
        m_Pitch = -89.0f;
    
    UpdateVectors();
    UpdateViewMatrix();
}

void Camera::ProcessKeyboard(int key, float deltaTime) {
    float velocity = m_MovementSpeed * deltaTime;
    
    if (key == SDLK_W)
        Move(m_Front * velocity);
    if (key == SDLK_S)
        Move(-m_Front * velocity);
    if (key == SDLK_A)
        Move(-m_Right * velocity);
    if (key == SDLK_D)
        Move(m_Right * velocity);
    if (key == SDLK_Q)
        Move(-m_Up * velocity);
    if (key == SDLK_E)
        Move(m_Up * velocity);
}

void Camera::ProcessMouseMovement(float xoffset, float yoffset, bool constrainPitch) {
    xoffset *= m_MouseSensitivity;
    yoffset *= m_MouseSensitivity;
    
    m_Yaw += xoffset;
    m_Pitch += yoffset;
    
    if (constrainPitch) {
        if (m_Pitch > 89.0f)
            m_Pitch = 89.0f;
        if (m_Pitch < -89.0f)
            m_Pitch = -89.0f;
    }
    
    UpdateVectors();
    UpdateViewMatrix();
}

void Camera::ProcessMouseScroll(float yoffset) {
    m_FOV -= yoffset * m_ZoomSensitivity;
    
    if (m_FOV < 1.0f)
        m_FOV = 1.0f;
    if (m_FOV > 120.0f)
        m_FOV = 120.0f;
    
    if (m_ProjectionType == CameraProjection::Perspective) {
        SetPerspective(m_FOV, m_AspectRatio, m_NearPlane, m_FarPlane);
    }
}

void Camera::UpdateViewMatrix() {
    m_ViewMatrix = glm::lookAt(m_Position, m_Position + m_Front, m_Up);
}

void Camera::UpdateVectors() {
    // Calculate the new front vector
    glm::vec3 front;
    front.x = cos(glm::radians(m_Yaw)) * cos(glm::radians(m_Pitch));
    front.y = sin(glm::radians(m_Pitch));
    front.z = sin(glm::radians(m_Yaw)) * cos(glm::radians(m_Pitch));
    m_Front = glm::normalize(front);

    // Re-calculate the right and up vectors
    m_Right = glm::normalize(glm::cross(m_Front, m_WorldUp));
    m_Up = glm::normalize(glm::cross(m_Right, m_Front));
}

// ============================================================================
// Orbital Camera Controls
// ============================================================================

void Camera::SetOrbitTarget(const glm::vec3& target) {
    m_OrbitTarget = target;

    // Calculate current distance and angles from position to target
    glm::vec3 offset = m_Position - m_OrbitTarget;
    m_OrbitDistance = glm::length(offset);

    if (m_OrbitDistance > 0.001f) {
        glm::vec3 direction = glm::normalize(offset);
        m_OrbitPitch = glm::degrees(asin(direction.y));
        m_OrbitYaw = glm::degrees(atan2(direction.z, direction.x));
    }

    // Update view to look at target
    LookAt(m_OrbitTarget);
}

void Camera::OrbitAroundTarget(float deltaYaw, float deltaPitch) {
    // Update orbital angles
    m_OrbitYaw += deltaYaw * m_MouseSensitivity;
    m_OrbitPitch += deltaPitch * m_MouseSensitivity;

    // Constrain pitch to prevent flipping
    if (m_OrbitPitch > 89.0f)
        m_OrbitPitch = 89.0f;
    if (m_OrbitPitch < -89.0f)
        m_OrbitPitch = -89.0f;

    // Calculate new camera position in spherical coordinates
    float yawRad = glm::radians(m_OrbitYaw);
    float pitchRad = glm::radians(m_OrbitPitch);

    glm::vec3 offset;
    offset.x = m_OrbitDistance * cos(pitchRad) * cos(yawRad);
    offset.y = m_OrbitDistance * sin(pitchRad);
    offset.z = m_OrbitDistance * cos(pitchRad) * sin(yawRad);

    m_Position = m_OrbitTarget + offset;

    // Update view matrix to look at target
    m_ViewMatrix = glm::lookAt(m_Position, m_OrbitTarget, m_WorldUp);

    // Update camera vectors
    m_Front = glm::normalize(m_OrbitTarget - m_Position);
    m_Right = glm::normalize(glm::cross(m_Front, m_WorldUp));
    m_Up = glm::normalize(glm::cross(m_Right, m_Front));
}

void Camera::ZoomToTarget(float delta) {
    // Proportional zoom: each scroll unit moves 10% of the current distance,
    // so the camera works at any scene scale (small 1-unit models or 1000-unit scenes).
    float factor = 1.0f - delta * 0.1f * m_ZoomSensitivity;
    factor = glm::clamp(factor, 0.01f, 100.0f);  // prevent negative or extreme jumps
    m_OrbitDistance *= factor;

    // Allow distances from a tiny fraction of the scene up to virtually unlimited
    if (m_OrbitDistance < 0.001f) m_OrbitDistance = 0.001f;

    // Recalculate position with new distance
    float yawRad = glm::radians(m_OrbitYaw);
    float pitchRad = glm::radians(m_OrbitPitch);

    glm::vec3 offset;
    offset.x = m_OrbitDistance * cos(pitchRad) * cos(yawRad);
    offset.y = m_OrbitDistance * sin(pitchRad);
    offset.z = m_OrbitDistance * cos(pitchRad) * sin(yawRad);

    m_Position = m_OrbitTarget + offset;

    // Update view matrix
    m_ViewMatrix = glm::lookAt(m_Position, m_OrbitTarget, m_WorldUp);
}

void Camera::FrameBoundingBox(const glm::vec3& center, const glm::vec3& size, float marginFactor) {
    // Apply margin to the size
    glm::vec3 adjustedSize = size * marginFactor;

    // Calculate the radius of the bounding sphere
    float radius = glm::length(adjustedSize) * 0.5f;

    // Calculate the distance needed to fit the sphere in view
    // We need to account for both vertical and horizontal FOV
    float fovRadians = glm::radians(m_FOV);

    // Calculate distance for vertical FOV
    float distanceVertical = radius / std::tan(fovRadians * 0.5f);

    // Calculate distance for horizontal FOV (accounting for aspect ratio)
    float horizontalFov = 2.0f * std::atan(std::tan(fovRadians * 0.5f) * m_AspectRatio);
    float distanceHorizontal = radius / std::tan(horizontalFov * 0.5f);

    // Use the larger distance to ensure model fits in both dimensions
    float distance = glm::max(distanceVertical, distanceHorizontal);

    // No additional multiplier - the margin factor already provides spacing
    // Ensure minimum distance to avoid near plane clipping
    distance = glm::max(distance, radius * 1.2f);

    // Position camera at a 45-degree angle (front-top-right view)
    // This provides a good default viewing angle for most models
    float yawRad = glm::radians(45.0f);
    float pitchRad = glm::radians(20.0f);  // Reduced from 30 to 20 degrees for lower viewpoint

    glm::vec3 offset;
    offset.x = distance * cos(pitchRad) * cos(yawRad);
    offset.y = distance * sin(pitchRad);
    offset.z = distance * cos(pitchRad) * sin(yawRad);

    // Calculate camera position from the center
    m_Position = center + offset;

    // For the look-at target, aim lower to see more of the top of the model
    // This keeps the camera at its calculated position but looks down slightly
    glm::vec3 adjustedCenter = center;
    adjustedCenter.y -= size.y * 0.15f;  // Look slightly below center to capture top features

    // Set orbital camera to target the adjusted center (raised for better framing)
    m_OrbitTarget = adjustedCenter;
    m_OrbitDistance = distance;
    m_OrbitYaw = 45.0f;
    m_OrbitPitch = 20.0f;  // Match the reduced pitch angle

    // Update view matrix to look at the adjusted center
    m_ViewMatrix = glm::lookAt(m_Position, adjustedCenter, m_WorldUp);

    // Update camera vectors
    m_Front = glm::normalize(adjustedCenter - m_Position);
    m_Right = glm::normalize(glm::cross(m_Front, m_WorldUp));
    m_Up = glm::normalize(glm::cross(m_Right, m_Front));

    // Adjust far plane if needed to accommodate the model
    if (distance + radius > m_FarPlane * 0.8f) {
        SetPerspective(m_FOV, m_AspectRatio, m_NearPlane, (distance + radius) * 2.0f);
    }
}

} // namespace metagfx