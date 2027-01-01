// ============================================================================
// src/renderer/path/path.glsl
//
// Follows light backwards from the camera. See sampling.glsl for the rules of this folder, and include that
// file, bsdf.glsl and lights.glsl first. The includer also provides:
//   struct Ray, struct Hit, bool traceClosest(Ray, out Hit), bool traceAny(Ray), bool traceShadow(Ray)   As in trace.glsl
//   struct Surface, Surface getSurface(Ray, Hit)   As in surface.glsl, and:
//       vec3 geometricNormal   Of the triangle, on the side of the ray
//       bool shines            emission is for this side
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

// How much light goes from one end of the ray to the other. With straightGlass, glass does not bend it, and only takes
// away what it reflects. Otherwise it blocks the light.
vec3 traceLight(Ray ray, bool straightGlass) {
    if (!straightGlass) return traceAny(ray) ? vec3(0.0f) : vec3(1.0f);
    if (traceShadow(ray)) return vec3(0.0f);  // Most often enough, and faster

    vec3 through = vec3(1.0f);
    const float size = length(ray.direction);
    for (uint i = 0u; i < 32u; i++) {
        Hit hit;
        if (!traceClosest(ray, hit)) return through;
        const Surface surface = getSurface(ray, hit);
        if (!surface.glass) break;  // A mesh that glows
        through = through * surface.albedo * (1.0f - straightReflection(surface, -ray.direction / size));
        ray.tMin = hit.t + length(leaveSurface(surface.position, surface.geometricNormal, hit.t * size) - surface.position) / size;
    }
    return vec3(0.0f);
}

// Light that reaches the surface straight from a random point of the glowing triangles, and is reflected
vec3 sampleTriangles(Surface surface, vec3 toViewer, vec3 origin, uint strategy, bool straightGlass, INOUT(uint) state) {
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
    const vec3 through = traceLight(ray, straightGlass);
    if (through.x <= 0.0f && through.y <= 0.0f && through.z <= 0.0f) return vec3(0.0f);
    const float density = light.density * squaredDistance / facing;  // Per solid angle
    const float weight = strategy == PATH_BOTH ? strategyWeight(density, surfaceDensity) : 1.0f;
    return through * reflected * lightRadiance(low, weights) * (weight / density);
}

// The same from a random direction of the sky
vec3 sampleSkyLight(Surface surface, vec3 toViewer, vec3 origin, uint strategy, bool straightGlass, INOUT(uint) state) {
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
    const vec3 through = traceLight(ray, straightGlass);
    if (through.x <= 0.0f && through.y <= 0.0f && through.z <= 0.0f) return vec3(0.0f);
    const float weight = strategy == PATH_BOTH ? strategyWeight(density, surfaceDensity) : 1.0f;
    return through * reflected * (weight / density);
}

// The same from one of the directional, point and spot lights. The more a light would add here without shadows, the
// more often it is chosen. Rays never hit these lights, so there is no other way to find them.
vec3 sampleSmallLights(Surface surface, vec3 toViewer, vec3 origin, bool straightGlass, INOUT(uint) state) {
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
    if (chosenWeight <= 0.0f) return vec3(0.0f);
    return traceLight(ray, straightGlass) * chosen * (total / chosenWeight);
}

// Whether light counts that a path finds by chance
const uint PATH_ALL_LIGHT = 0u;
const uint PATH_SHARED_LIGHT = 1u;  // The last surface has also looked for it
const uint PATH_NO_LIGHT = 2u;

// The light that arrives at the start of the ray, for one random path. The average of many is the result.
// Its direction needs unit length.
//
// straightGlass: glass bends light on the way to the camera, directly or in mirrors. Behind other surfaces, light
// goes straight through it, and what it reflects is lost. So lamps behind glass can be found by choosing a point of them.
// Without it, glass is exact, but the light of small lamps behind it is only found by chance, which is very noisy.
vec3 tracePath(Ray cameraRay, uint maxBounces, uint strategy, bool straightGlass, INOUT(uint) state) {
    vec3 light = vec3(0.0f);
    vec3 throughput = vec3(1.0f);  // How much of what is found next reaches the camera
    float glassScale = 1.0f;  // Part of throughput that is undone when the path leaves the glass
    uint counts = PATH_ALL_LIGHT;
    float density = 0.0f;  // Of the direction that the last surface has chosen
    float travelled = 0.0f;  // From there to the start of the ray, through glass
    bool bends = true;
    Ray ray = cameraRay;
    for (uint bounce = 0u; bounce <= maxBounces; bounce++) {
        Hit hit;
        if (!traceClosest(ray, hit)) {
            float skyDensity;
            const vec3 radiance = skyRadiance(ray.direction, skyDensity);
            float weight = counts == PATH_NO_LIGHT ? 0.0f : 1.0f;
            if (counts == PATH_SHARED_LIGHT && skyDensity > 0.0f) {
                if (strategy == PATH_BOTH) weight = strategyWeight(density, skyDensity);
                else if (strategy == PATH_ONLY_LIGHTS) weight = 0.0f;
            }
            light += throughput * radiance * weight;
            break;
        }
        Surface surface = getSurface(ray, hit);

        // sampleTriangles() may have found it too, on the surface before
        float weight = counts == PATH_NO_LIGHT ? 0.0f : 1.0f;
        if (counts == PATH_SHARED_LIGHT && surface.lightDensity > 0.0f) {
            const float facing = abs(dot(surface.geometricNormal, ray.direction));
            const float distance = travelled + hit.t;
            if (strategy == PATH_BOTH) weight = strategyWeight(density * facing, surface.lightDensity * distance * distance);
            else if (strategy == PATH_ONLY_LIGHTS) weight = 0.0f;
        }
        if (surface.shines) light += throughput * surface.emission * weight;
        if (bounce == maxBounces) break;

        // A normal map, or the vertices, can turn the normal away from the viewer, which no real surface does
        const vec3 toViewer = -ray.direction;
        const float cosToViewer = dot(surface.normal, toViewer);
        if (cosToViewer < 0.01f) surface.normal = normalize(surface.normal + (0.01f - cosToViewer) * toViewer);

        vec3 direction;
        vec3 reflected;
        if (surface.glass && !bends) {
            if (randomFloat(state) >= straightReflection(surface, toViewer)) {
                direction = ray.direction;
                reflected = surface.albedo;
                travelled += hit.t;
            } else {
                direction = normalize(2.0f * dot(surface.normal, toViewer) * surface.normal - toViewer);
                reflected = vec3(1.0f);
                counts = PATH_NO_LIGHT;
            }
        } else if (surface.glass) {
            float scale;
            direction = sampleGlass(surface, toViewer, state, reflected, scale);
            reflected = reflected * scale;
            glassScale *= scale;
            counts = PATH_ALL_LIGHT;
        } else if (surface.mirror) {
            direction = sampleMirror(surface, toViewer, reflected);
            if (counts != PATH_NO_LIGHT) counts = PATH_ALL_LIGHT;
        } else {
            const vec3 origin = leaveSurface(surface.position, surface.geometricNormal, hit.t);
            light += throughput * sampleSmallLights(surface, toViewer, origin, straightGlass, state);
            if (strategy != PATH_ONLY_SURFACES) {
                light += throughput * sampleTriangles(surface, toViewer, origin, strategy, straightGlass, state);
                light += throughput * sampleSkyLight(surface, toViewer, origin, strategy, straightGlass, state);
            }
            if (!sampleSurface(surface, toViewer, state, direction, reflected, density)) break;
            counts = PATH_SHARED_LIGHT;
            travelled = 0.0f;
            bends = !straightGlass;
        }
        throughput = throughput * reflected;

        // Paths that carry little light end at random. The others make up for them (Russian roulette).
        if (bounce >= 3u) {
            const float survival = min(max(throughput.x, max(throughput.y, throughput.z)) / glassScale, 0.95f);
            if (randomFloat(state) >= survival) break;
            throughput = throughput / survival;
        }

        const vec3 side = dot(surface.geometricNormal, direction) >= 0.0f ? surface.geometricNormal : -surface.geometricNormal;
        ray.origin = leaveSurface(surface.position, side, hit.t);
        ray.tMin = 0.0f;
        ray.direction = direction;
        ray.tMax = PATH_FAR;
    }
    return light;
}
