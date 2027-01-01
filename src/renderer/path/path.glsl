// ============================================================================
// src/renderer/path/path.glsl
//
// Follows light backwards from the camera. See sampling.glsl for the rules of this folder, and include that
// file and bsdf.glsl first. The includer also provides:
//   struct Ray, struct Hit, bool traceClosest(Ray, out Hit), bool traceAny(Ray)   As in trace.glsl
//   struct Surface, Surface getSurface(Ray, Hit)   As in surface.glsl, with geometricNormal on the side of the ray
//   uint lightTriangleCount(), LightTriangle lightTriangle(uint index)
// ============================================================================

// Infinities would upset the GPU
const float PATH_FAR = 1e20f;

// Start of a ray that leaves the surface. Far enough to not hit it again, whatever the size of the scene.
vec3 leaveSurface(vec3 position, vec3 normal, float distance) {
    const vec3 size = abs(position);
    const float offset = 1e-5f * (max(size.x, max(size.y, size.z)) + distance);
    return position + offset * normal;
}

// Light that reaches the surface straight from a random point of the lights, and is reflected
vec3 sampleLights(Surface surface, vec3 origin, INOUT(uint) state) {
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

    const vec3 reflected = evaluateSurface(surface, toLight);
    if (reflected.x <= 0.0f && reflected.y <= 0.0f && reflected.z <= 0.0f) return vec3(0.0f);

    // Stop in front of the light, which would block the ray otherwise
    Ray ray;
    ray.origin = origin;
    ray.tMin = 0.0f;
    ray.direction = leaveSurface(point, side, 0.0f) - origin;
    ray.tMax = 1.0f;
    if (traceAny(ray)) return vec3(0.0f);
    return reflected * light.radiance * (facing / (squaredDistance * light.density));
}

// The light that arrives at the start of the ray, for one random path. The average of many is the result.
// Its direction needs unit length.
vec3 tracePath(Ray cameraRay, uint maxBounces, INOUT(uint) state) {
    vec3 light = vec3(0.0f);
    vec3 throughput = vec3(1.0f);  // How much of what is found next reaches the camera
    Ray ray = cameraRay;
    for (uint bounce = 0u; bounce <= maxBounces; bounce++) {
        Hit hit;
        if (!traceClosest(ray, hit)) break;
        const Surface surface = getSurface(ray, hit);

        // Later on, sampleLights() has already counted it
        if (bounce == 0u) light += throughput * surface.emission;
        if (bounce == maxBounces) break;

        const vec3 origin = leaveSurface(surface.position, surface.geometricNormal, hit.t);
        light += throughput * sampleLights(surface, origin, state);

        vec3 direction;
        vec3 weight;
        if (!sampleSurface(surface, state, direction, weight)) break;
        throughput = throughput * weight;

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
