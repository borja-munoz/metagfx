// ============================================================================
// src/renderer/trace.glsl
//
// Traces rays through a RayTracingScene in a compute shader:
//   bool traceClosest(Ray ray, out Hit hit)
//   bool traceAny(Ray ray)
//
// Uses bindings 0 to 3. Compile each shader twice, once per path:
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

#ifdef TRACE_HARDWARE
#include "trace_hardware.glsl"
#else
#include "trace_bvh.glsl"
#endif
