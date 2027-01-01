// ============================================================================
// src/renderer/path/bsdf.glsl
//
// How surfaces reflect light. See sampling.glsl for the rules of this folder.
// Both directions point away from the surface.
// ============================================================================

// Reflected light per incoming light, including the cosine
vec3 evaluateSurface(Surface surface, vec3 toLight) {
    const float cosine = dot(surface.normal, toLight);
    // The triangle decides what is behind the surface, whatever its normals say
    if (cosine <= 0.0f || dot(surface.geometricNormal, toLight) <= 0.0f) return vec3(0.0f);
    return surface.albedo * (cosine / PATH_PI);
}

// A direction that the surface reflects light from, and how much of it, divided by the probability.
// Returns false if there is none.
bool sampleSurface(Surface surface, INOUT(uint) state, OUT(vec3) toLight, OUT(vec3) weight) {
    toLight = sampleCosine(surface.normal, state);
    weight = surface.albedo;
    return dot(surface.geometricNormal, toLight) > 0.0f;
}
