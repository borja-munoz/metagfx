// ============================================================================
// src/renderer/path/sampling.glsl
//
// Random numbers and directions for the path tracer.
//
// The files in this folder are compiled as GLSL and, by PathTracer.cpp, as C++ with GLM. So:
//   - numbers end in f
//   - no swizzles such as v.xyz
//   - OUT(type) and INOUT(type) instead of out and inout
// ============================================================================

#ifdef __cplusplus
#define OUT(type) type&
#define INOUT(type) type&
#else
#define OUT(type) out type
#define INOUT(type) inout type
#endif

const float PATH_PI = 3.14159265f;

// PCG (O'Neill), with the output function for 32 bits
uint randomUint(INOUT(uint) state) {
    state = state * 747796405u + 2891336453u;
    const uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}

// In [0, 1)
float randomFloat(INOUT(uint) state) {
    return float(randomUint(state) >> 8u) / 16777216.0f;
}

// Each sample of each pixel gets numbers of its own, whoever calculates it
uint randomSeed(uvec2 pixel, uint index) {
    uint state = pixel.x;
    state = randomUint(state) + pixel.y;
    state = randomUint(state) + index;
    return randomUint(state);
}

// From a space where z is the normal (Duff et al., "Building an Orthonormal Basis, Revisited"). Both signs work here, so
// they change where few surfaces are. At 0, rounding would decide for every upright wall, and the GPU and the CPU would
// follow different paths.
vec3 fromNormalSpace(vec3 v, vec3 normal) {
    const float s = normal.z >= -0.6f ? 1.0f : -1.0f;
    const float a = -1.0f / (s + normal.z);
    const float b = normal.x * normal.y * a;
    const vec3 tangent = vec3(1.0f + s * normal.x * normal.x * a, s * b, -s * normal.x);
    const vec3 bitangent = vec3(b, s + normal.y * normal.y * a, -normal.y);
    return v.x * tangent + v.y * bitangent + v.z * normal;
}

// Around the normal, with a probability of cos / PI
vec3 sampleCosine(vec3 normal, INOUT(uint) state) {
    const float u = randomFloat(state);
    const float angle = 2.0f * PATH_PI * randomFloat(state);
    const float radius = sqrt(u);
    return normalize(fromNormalSpace(vec3(radius * cos(angle), radius * sin(angle), sqrt(1.0f - u)), normal));
}

// Weights of a triangle's second and third vertex, evenly over its surface
vec2 sampleTriangle(INOUT(uint) state) {
    const float root = sqrt(randomFloat(state));
    const float v = randomFloat(state);
    return vec2(root * (1.0f - v), root * v);
}

// One of the triangles that glow. lightTriangle(), which the includer provides, returns them.
struct LightTriangle {
    vec3 corner;
    vec3 edgeU;  // From the corner to the other two
    vec3 edgeV;
    vec3 normal;  // On the side that shines
    vec3 radiance;  // On average, if there is a texture
    float cumulative;  // Probability to choose this triangle or one before it. The last one has 1.
    float density;  // Probability to choose a point on it, per area
    bool twoSided;
};
