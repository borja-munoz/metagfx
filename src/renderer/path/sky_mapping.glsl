// ============================================================================
// src/renderer/path/sky_mapping.glsl
// See sampling.glsl for the rules of this folder, and include that file first.
// ============================================================================

// PBRT v4's layout of the sky: the upper half (z > 0) is a rhombus in the middle of the square, and the lower
// half fills the corners. Equal areas are equal solid angles (Clarberg, "Fast Equal-Area Mapping of the (Hemi)Sphere").
vec2 skyPosition(vec3 direction) {
    const float x = abs(direction.x);
    const float y = abs(direction.y);
    const float r = sqrt(max(0.0f, 1.0f - abs(direction.z)));
    const float larger = max(x, y);
    float share = larger == 0.0f ? 0.0f : atan(min(x, y) / larger) * 2.0f / PATH_PI;
    if (x < y) share = 1.0f - share;

    float v = share * r;
    float u = r - v;
    if (direction.z < 0.0f) {
        const float swapped = 1.0f - v;
        v = 1.0f - u;
        u = swapped;
    }
    return vec2(direction.x < 0.0f ? -u : u, direction.y < 0.0f ? -v : v) * 0.5f + vec2(0.5f);
}

vec3 skyDirection(vec2 position) {
    const float u = 2.0f * position.x - 1.0f;
    const float v = 2.0f * position.y - 1.0f;
    const float toEdge = 1.0f - abs(u) - abs(v);
    const float r = 1.0f - abs(toEdge);
    const float angle = (r <= 0.0f ? 1.0f : (abs(v) - abs(u)) / r + 1.0f) * PATH_PI / 4.0f;
    const float z = toEdge < 0.0f ? r * r - 1.0f : 1.0f - r * r;
    const float radius = r * sqrt(max(2.0f - r * r, 0.0f));
    return vec3((u < 0.0f ? -radius : radius) * cos(angle), (v < 0.0f ? -radius : radius) * sin(angle), z);
}
