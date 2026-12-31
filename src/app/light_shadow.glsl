// ============================================================================
// src/app/light_shadow.glsl
// Ray-traced shadows of model.frag, on both paths of trace.glsl
// ============================================================================
#define TRACE_BINDING 15
#include "../renderer/trace.glsl"

// Beyond any scene, but still far from overflowing
const float DIRECTIONAL_LIGHT_DISTANCE = 1e20;

// 0.0 = the light is blocked, 1.0 = it is visible, or does not reach the surface anyway.
// shadingNormal is the one used for lighting, vertexNormal does not need unit length.
float traceLightShadow(LightData light, vec3 position, vec3 shadingNormal, vec3 vertexNormal) {
    const int type = int(light.positionAndType.w);
    const bool directional = type == LIGHT_TYPE_DIRECTIONAL;
    vec3 toLight = directional ? normalize(-light.directionAndRange.xyz)
                               : normalize(light.positionAndType.xyz - position);

    if (dot(shadingNormal, toLight) <= 0.0) return 1.0;
    if (type == LIGHT_TYPE_SPOT &&
        dot(-toLight, normalize(light.directionAndRange.xyz)) <= cos(light.spotAngles.y)) return 1.0;

    // The same offset as for shadow maps
    const vec3 normal = vertexNormal * inversesqrt(max(dot(vertexNormal, vertexNormal), 1e-8));
    const float grazing = 1.0 - clamp(dot(normal, toLight), 0.0, 1.0);
    const vec3 origin = position + shadow.bias * (toLight + NORMAL_BIAS_SCALE * grazing * normal);

    float distance = DIRECTIONAL_LIGHT_DISTANCE;
    if (!directional) {
        toLight = light.positionAndType.xyz - origin;
        distance = length(toLight);
        toLight /= max(distance, 1e-20);
        // An area light is a point on or in its own mesh, where rounding would decide whether that is hit
        distance = max(distance - shadow.bias, 0.0);
    }
    return traceAny(Ray(origin, 0.0, toLight, distance)) ? 0.0 : 1.0;
}
