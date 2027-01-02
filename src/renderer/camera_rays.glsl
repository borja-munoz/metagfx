// ============================================================================
// src/renderer/camera_rays.glsl
//
// Rays through the pixels of a camera (CameraRays.h). Include trace.glsl first.
// ============================================================================

// The start of the rays on the near plane, and the way from there to the far plane. Both change
// evenly from pixel to pixel, so the CPU only computes them at the corners.
struct CameraRays {
    vec4 start;
    vec4 startPerColumn;
    vec4 startPerRow;
    vec4 offset;
    vec4 offsetPerColumn;
    vec4 offsetPerRow;
};

// The center of the first pixel is at 0.5. Ends at the far plane.
Ray cameraRay(CameraRays rays, vec2 position) {
    const vec3 offset = rays.offset.xyz + position.x * rays.offsetPerColumn.xyz + position.y * rays.offsetPerRow.xyz;
    Ray result;
    result.origin = rays.start.xyz + position.x * rays.startPerColumn.xyz + position.y * rays.startPerRow.xyz;
    result.tMin = 0.0;
    result.tMax = length(offset);
    result.direction = offset / result.tMax;
    return result;
}
