// ============================================================================
// src/renderer/light_shadow.glsl
// Ray-traced shadows, on both paths of trace.glsl. Include it after trace.glsl and shading.glsl.
// ============================================================================

// Beyond any scene, but still far from overflowing
const float DIRECTIONAL_LIGHT_DISTANCE = 1e20;

// PCG2D (Jarzynski and Olano, "Hash Functions for GPU Rendering"): two random numbers in [0, 1)
vec2 randomNumbers(uvec2 v) {
    v = v * 1664525u + 1013904223u;
    v.x += v.y * 1664525u;
    v.y += v.x * 1664525u;
    v ^= v >> 16u;
    v.x += v.y * 1664525u;
    v.y += v.x * 1664525u;
    v ^= v >> 16u;
    return vec2(v >> 8u) / 16777216.0;
}

// Part of the light that is visible: 0.0 = none, 1.0 = all, or the surface is outside a spot light's cone.
// shadingNormal is the one used for lighting, vertexNormal does not need unit length. maxRays is for lights
// with a size, 0 = one ray to the center. Each pixel and light (index) has its own random numbers.
float traceLightShadow(LightData light, LightShape shape, vec3 position, vec3 shadingNormal, vec3 vertexNormal,
                       float bias, uint maxRays, uvec2 pixel, uint index) {
    const int type = int(light.positionAndType.w);
    const bool directional = type == LIGHT_TYPE_DIRECTIONAL;
    const vec3 toLight = directional ? normalize(-light.directionAndRange.xyz)
                                     : normalize(light.positionAndType.xyz - position);

    // One of them faces away from the other, so there is no light to block
    if (dot(shadingNormal, toLight) <= 0.0) return 0.0;
    if (type == LIGHT_TYPE_AREA && areaLightFacing(light, toLight) <= 0.0) return 0.0;
    if (type == LIGHT_TYPE_SPOT &&
        dot(-toLight, normalize(light.directionAndRange.xyz)) <= cos(light.spotAngles.y)) return 1.0;

    // The same offset as for shadow maps
    const vec3 normal = vertexNormal * inversesqrt(max(dot(vertexNormal, vertexNormal), 1e-8));
    const float grazing = 1.0 - clamp(dot(normal, toLight), 0.0, 1.0);
    const vec3 origin = position + bias * (toLight + NORMAL_BIAS_SCALE * grazing * normal);

    // From the light's center to its edges: those of a rectangle, or of the disc that a sphere looks like
    const float radius = shape.halfU.w;
    vec3 halfU = shape.halfU.xyz;
    vec3 halfV = shape.halfV.xyz;
    if (radius > 0.0) {
        halfU = radius * normalize(cross(toLight, abs(toLight.y) < 0.9 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0)));
        halfV = cross(toLight, halfU);
    }
    const bool soft = maxRays > 0u && (dot(halfU, halfU) > 0.0 || dot(halfV, halfV) > 0.0);
    const uint rays = soft ? maxRays : 1u;

    // Each pixel shifts the same even pattern (R2, by Martin Roberts) by a random amount
    const vec2 shift = soft ? randomNumbers(pixel + uvec2(0u, index * 65536u)) : vec2(0.0);
    float visible = 0.0;
    for (uint i = 0u; i < rays; i++) {
        vec3 offset = vec3(0.0);
        if (soft) {
            const vec2 u = fract(shift + float(i) * vec2(0.7548777, 0.5698403));
            const vec2 inDisc = sqrt(u.x) * vec2(cos(2.0 * PI * u.y), sin(2.0 * PI * u.y));
            const vec2 onLight = radius > 0.0 ? inDisc : 2.0 * u - 1.0;
            offset = onLight.x * halfU + onLight.y * halfV;
        }

        vec3 direction = toLight + offset;
        float distance = DIRECTIONAL_LIGHT_DISTANCE;
        if (!directional) {
            direction = light.positionAndType.xyz + offset - origin;
            distance = length(direction);
            direction /= max(distance, 1e-20);
            // An area light is a point on or in its own mesh, where rounding would decide whether that is hit
            distance = max(distance - bias, 0.0);
        }
        if (soft && dot(direction, normal) <= 0.0) continue;  // This part of the light is behind the surface
        if (!traceShadow(Ray(origin, 0.0, direction, distance))) visible += 1.0;
    }
    return visible / float(rays);
}
