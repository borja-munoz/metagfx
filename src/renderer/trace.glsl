// ============================================================================
// src/renderer/trace.glsl
//
// Traces rays through a RayTracingScene in a compute or fragment shader:
//   bool traceClosest(Ray ray, out Hit hit)
//   bool traceAny(Ray ray)
//   bool traceShadow(Ray ray)  Passes through the meshes that do not block light
//
// Uses four bindings, from TRACE_BINDING on (0 if it is not defined). Compile each shader twice, once per path:
//   glslangValidator -V name.comp -o name.comp.spv
//   glslangValidator -V --target-env vulkan1.2 -DTRACE_HARDWARE name.comp -o name_hardware.comp.spv
// ============================================================================

// Hits count when tMin < t < tMax. The direction does not have to be normalized. tMax must be finite.
struct Ray {
    vec3 origin;
    float tMin;
    vec3 direction;
    float tMax;
};

struct Hit {
    float t;  // In multiples of the ray's direction
    uint mesh;
    uint triangle;  // Triangle in the mesh
    uint instance;  // Index into the transforms
    vec2 barycentrics;  // Weights of the triangle's second and third vertex
    bool frontFace;
};

// Tests the bits, since compilers may assume that there are no infinities or NaNs
bool traceIsFinite(vec3 v) {
    return all(notEqual(floatBitsToUint(v) & uvec3(0x7F800000u), uvec3(0x7F800000u)));
}

#ifndef TRACE_BINDING
#define TRACE_BINDING 0
#endif

#ifdef TRACE_HARDWARE
#include "trace_hardware.glsl"
#else
#include "trace_bvh.glsl"
#endif
