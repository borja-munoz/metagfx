// ============================================================================
// src/renderer/path/path.glsl
//
// Follows light backwards from the camera. See sampling.glsl for the rules of this folder, and include that
// file, bsdf.glsl and lights.glsl first. The includer also provides:
//   struct Ray, struct Hit, bool traceClosest(Ray, out Hit), bool traceAny(Ray)   As in trace.glsl
//   struct Surface, Surface getSurface(Ray, Hit)   As in surface.glsl, and:
//       vec3 geometricNormal   Of the triangle, on the side of the ray
//       float lightDensity     LightTriangle.density if this is one of them, otherwise 0
//   uint lightTriangleCount(), LightTriangle lightTriangle(uint index)
//   vec3 lightRadiance(uint index, vec2 weights)   At a point of the triangle, by the weights of its last two corners
// ============================================================================

// Infinities would upset the GPU
const float PATH_FAR = 1e20f;

// Start of a ray that leaves the surface. Far enough to not hit it again, whatever the size of the scene.
vec3 leaveSurface(vec3 position, vec3 normal, float distance) {
    const vec3 size = abs(position);
    const float offset = 1e-5f * (max(size.x, max(size.y, size.z)) + distance);
    return position + offset * normal;
}

// Light can be found in two ways: by choosing a point of a light, or by chance, in a direction that the surface reflects
// well. Each is good where the other is noisy, so both count, weighted by how likely each was to find it
// (multiple importance sampling with Veach's power heuristic). The other strategies are for tests.
const uint PATH_BOTH = 0u;
const uint PATH_ONLY_LIGHTS = 1u;
const uint PATH_ONLY_SURFACES = 2u;

float strategyWeight(float density, float otherDensity) {
    const float ratio = otherDensity / density;  // Squaring the densities could overflow
    return 1.0f / (1.0f + ratio * ratio);
}

// Light that reaches the surface straight from a random point of the glowing triangles, and is reflected
vec3 sampleTriangles(Surface surface, vec3 toViewer, vec3 origin, uint strategy, INOUT(uint) state) {
    const uint count = lightTriangleCount();
    if (count == 0u) return vec3(0.0f);

    // The first triangle whose cumulative probability is larger
    const float choice = randomFloat(state);
    uint low = 0u;
    uint high = count - 1u;
    while (low < high) {
        const uint middle = (low + high) / 2u;
        if (lightTriangle(middle).cumulative > choice) high = middle;
        else low = middle + 1u;
    }
    const LightTriangle light = lightTriangle(low);
    const vec2 weights = sampleTriangle(state);
    const vec3 point = light.corner + weights.x * light.edgeU + weights.y * light.edgeV;

    vec3 toLight = point - origin;
    const float squaredDistance = dot(toLight, toLight);
    if (squaredDistance <= 0.0f) return vec3(0.0f);
    toLight = toLight * inversesqrt(squaredDistance);

    float facing = -dot(light.normal, toLight);
    const vec3 side = facing >= 0.0f ? light.normal : -light.normal;
    if (light.twoSided) facing = abs(facing);
    if (facing <= 0.0f) return vec3(0.0f);

    float surfaceDensity;
    const vec3 reflected = evaluateSurface(surface, toViewer, toLight, surfaceDensity);
    if (reflected.x <= 0.0f && reflected.y <= 0.0f && reflected.z <= 0.0f) return vec3(0.0f);

    // Stop in front of the light, which would block the ray otherwise
    Ray ray;
    ray.origin = origin;
    ray.tMin = 0.0f;
    ray.direction = leaveSurface(point, side, 0.0f) - origin;
    ray.tMax = 1.0f;
    if (traceAny(ray)) return vec3(0.0f);
    const float density = light.density * squaredDistance / facing;  // Per solid angle
    const float weight = strategy == PATH_BOTH ? strategyWeight(density, surfaceDensity) : 1.0f;
    return reflected * lightRadiance(low, weights) * (weight / density);
}

// The same from a random direction of the sky
vec3 sampleSkyLight(Surface surface, vec3 toViewer, vec3 origin, uint strategy, INOUT(uint) state) {
    if (skySize() == 0u) return vec3(0.0f);
    vec3 toLight;
    float density;
    const vec3 radiance = sampleSky(state, toLight, density);
    float surfaceDensity;
    const vec3 reflected = radiance * evaluateSurface(surface, toViewer, toLight, surfaceDensity);
    if (density <= 0.0f || (reflected.x <= 0.0f && reflected.y <= 0.0f && reflected.z <= 0.0f)) return vec3(0.0f);

    Ray ray;
    ray.origin = origin;
    ray.tMin = 0.0f;
    ray.direction = toLight;
    ray.tMax = PATH_FAR;
    if (traceAny(ray)) return vec3(0.0f);
    const float weight = strategy == PATH_BOTH ? strategyWeight(density, surfaceDensity) : 1.0f;
    return reflected * (weight / density);
}

// The same from one of the directional, point and spot lights. The more a light would add here without shadows, the
// more often it is chosen. Rays never hit these lights, so there is no other way to find them.
vec3 sampleSmallLights(Surface surface, vec3 toViewer, vec3 origin, INOUT(uint) state) {
    vec3 chosen = vec3(0.0f);
    float chosenWeight = 0.0f;
    float total = 0.0f;
    Ray ray;
    ray.origin = origin;
    ray.tMin = 0.0f;
    for (uint i = 0u; i < smallLightCount(); i++) {
        vec3 toLight;
        float distance;
        const vec3 radiance = sampleSmallLight(smallLight(i), smallLightShape(i), origin, state, toLight, distance);
        float surfaceDensity;
        const vec3 reflected = radiance * evaluateSurface(surface, toViewer, toLight, surfaceDensity);
        const float weight = max(reflected.x, max(reflected.y, reflected.z));
        if (weight <= 0.0f) continue;
        total += weight;
        if (randomFloat(state) * total < weight) {
            chosen = reflected;
            chosenWeight = weight;
            ray.direction = toLight;
            ray.tMax = distance;
        }
    }
    if (chosenWeight <= 0.0f || traceAny(ray)) return vec3(0.0f);
    return chosen * (total / chosenWeight);
}

// The light that arrives at the start of the ray, for one random path. The average of many is the result.
// Its direction needs unit length.
vec3 tracePath(Ray cameraRay, uint maxBounces, uint strategy, INOUT(uint) state) {
    vec3 light = vec3(0.0f);
    vec3 throughput = vec3(1.0f);  // How much of what is found next reaches the camera
    float density = 0.0f;  // Of the direction of the ray, if a surface has chosen it
    Ray ray = cameraRay;
    for (uint bounce = 0u; bounce <= maxBounces; bounce++) {
        Hit hit;
        if (!traceClosest(ray, hit)) {
            float skyDensity;
            const vec3 radiance = skyRadiance(ray.direction, skyDensity);
            float weight = 1.0f;
            if (bounce > 0u && skyDensity > 0.0f) {
                if (strategy == PATH_BOTH) weight = strategyWeight(density, skyDensity);
                else if (strategy == PATH_ONLY_LIGHTS) weight = 0.0f;
            }
            light += throughput * radiance * weight;
            break;
        }
        Surface surface = getSurface(ray, hit);

        // sampleTriangles() may have found it too, on the surface before
        float weight = 1.0f;
        if (bounce > 0u && surface.lightDensity > 0.0f) {
            const float facing = abs(dot(surface.geometricNormal, ray.direction));
            if (strategy == PATH_BOTH) weight = strategyWeight(density * facing, surface.lightDensity * hit.t * hit.t);
            else if (strategy == PATH_ONLY_LIGHTS) weight = 0.0f;
        }
        light += throughput * surface.emission * weight;
        if (bounce == maxBounces) break;

        // A normal map, or the vertices, can turn the normal away from the viewer, which no real surface does
        const vec3 toViewer = -ray.direction;
        const float cosToViewer = dot(surface.normal, toViewer);
        if (cosToViewer < 0.01f) surface.normal = normalize(surface.normal + (0.01f - cosToViewer) * toViewer);

        const vec3 origin = leaveSurface(surface.position, surface.geometricNormal, hit.t);
        light += throughput * sampleSmallLights(surface, toViewer, origin, state);
        if (strategy != PATH_ONLY_SURFACES) {
            light += throughput * sampleTriangles(surface, toViewer, origin, strategy, state);
            light += throughput * sampleSkyLight(surface, toViewer, origin, strategy, state);
        }

        vec3 direction;
        vec3 reflected;
        if (!sampleSurface(surface, toViewer, state, direction, reflected, density)) break;
        throughput = throughput * reflected;

        // Paths that carry little light end at random. The others make up for them (Russian roulette).
        if (bounce >= 3u) {
            const float survival = min(max(throughput.x, max(throughput.y, throughput.z)), 0.95f);
            if (randomFloat(state) >= survival) break;
            throughput = throughput / survival;
        }

        ray.origin = origin;
        ray.tMin = 0.0f;
        ray.direction = direction;
        ray.tMax = PATH_FAR;
    }
    return light;
}
