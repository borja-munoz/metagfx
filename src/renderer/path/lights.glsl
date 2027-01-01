// ============================================================================
// src/renderer/path/lights.glsl
//
// The sky, and lights that are not part of the scene's geometry. See sampling.glsl for the rules of this folder,
// and include that file first. The includer also provides:
//   struct SkyTexel { vec3 radiance; float density; float threshold; uint other; }   See SkyLight.h
//   uint skySize()   Pixels per side, 0 = no sky
//   SkyTexel skyTexel(uint index), mat3 skyFromWorld(), mat3 worldFromSky()
//   struct LightData, struct LightShape, and the constants LIGHT_TYPE_   As in shading.glsl
//   uint smallLightCount(), LightData smallLight(uint index), LightShape smallLightShape(uint index)   No area lights
// ============================================================================

#include "sky_mapping.glsl"

vec3 skyColor(vec2 position) {
    const uint size = skySize();
    const float last = float(size - 1u);
    const float x = clamp(position.x * float(size) - 0.5f, 0.0f, last);
    const float y = clamp(position.y * float(size) - 0.5f, 0.0f, last);
    const uint left = uint(x);
    const uint top = uint(y);
    const uint right = min(left + 1u, size - 1u);
    const uint bottom = min(top + 1u, size - 1u);
    return mix(mix(skyTexel(top * size + left).radiance, skyTexel(top * size + right).radiance, x - float(left)),
               mix(skyTexel(bottom * size + left).radiance, skyTexel(bottom * size + right).radiance, x - float(left)), y - float(top));
}

// Light from a direction of the sky. density is the probability of sampleSky() to choose it, per solid angle.
vec3 skyRadiance(vec3 direction, OUT(float) density) {
    density = 0.0f;
    const uint size = skySize();
    if (size == 0u) return vec3(0.0f);
    const vec2 position = skyPosition(normalize(skyFromWorld() * direction));
    const uint x = min(uint(position.x * float(size)), size - 1u);
    const uint y = min(uint(position.y * float(size)), size - 1u);
    density = skyTexel(y * size + x).density;
    return skyColor(position);
}

// Needs a sky
vec3 sampleSky(INOUT(uint) state, OUT(vec3) toLight, OUT(float) density) {
    const uint size = skySize();
    uint index = randomUint(state) % (size * size);
    if (randomFloat(state) >= skyTexel(index).threshold) index = skyTexel(index).other;
    density = skyTexel(index).density;

    const float x = (float(index % size) + randomFloat(state)) / float(size);
    const float y = (float(index / size) + randomFloat(state)) / float(size);
    toLight = normalize(worldFromSky() * skyDirection(vec2(x, y)));
    return skyColor(vec2(x, y));
}

// What a directional, point or spot light sends to a position, from a random point of the light if it has a size.
// As bright as in calculatePBRLighting() of shading.glsl, where the size only matters for shadows.
vec3 sampleSmallLight(LightData light, LightShape shape, vec3 position, INOUT(uint) state, OUT(vec3) toLight, OUT(float) distance) {
    const int type = int(light.positionAndType.w);
    const vec3 axis = vec3(light.directionAndRange.x, light.directionAndRange.y, light.directionAndRange.z);
    const vec3 center = vec3(light.positionAndType.x, light.positionAndType.y, light.positionAndType.z);
    vec3 radiance = vec3(light.colorAndIntensity.x, light.colorAndIntensity.y, light.colorAndIntensity.z) * light.colorAndIntensity.w;

    // From here to the center. Directional lights have their size at a distance of 1.
    vec3 path = type == LIGHT_TYPE_DIRECTIONAL ? -normalize(axis) : center - position;
    const float toCenter = max(length(path), 1e-20f);
    if (type != LIGHT_TYPE_DIRECTIONAL) {
        const float fromRange = toCenter / light.directionAndRange.w;
        radiance = radiance / (light.spotAngles.z + light.spotAngles.w * toCenter + fromRange * fromRange);
    }
    if (type == LIGHT_TYPE_SPOT) {
        const float inner = cos(light.spotAngles.x);
        const float outer = cos(light.spotAngles.y);
        radiance = radiance * clamp((-dot(path, normalize(axis)) / toCenter - outer) / max(inner - outer, 1e-6f), 0.0f, 1.0f);
    }

    // On the disc that a sphere looks like
    const float radius = shape.halfU.w * sqrt(randomFloat(state));
    const float angle = 2.0f * PATH_PI * randomFloat(state);
    path = path + fromNormalSpace(vec3(radius * cos(angle), radius * sin(angle), 0.0f), path / toCenter);
    distance = max(length(path), 1e-20f);
    toLight = path / distance;
    if (type == LIGHT_TYPE_DIRECTIONAL) distance = 1e20f;
    return radiance;
}
