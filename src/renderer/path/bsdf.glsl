// ============================================================================
// src/renderer/path/bsdf.glsl
//
// How surfaces reflect light. See sampling.glsl for the rules of this folder.
// All directions point away from the surface.
//
// A matte base under a clear coating with an index of refraction of 1.5, or metal, or a mix of both. The coating
// and the metal are made of microfacets (GGX). Surface.specular = 0 removes the coating.
// ============================================================================

// Average reflection of the coating, for light from all directions
const float COATING_AVERAGE = 0.0918f;

// Reflected part of unpolarized light. eta is the index of refraction behind the surface, divided by the one in front.
float glassFresnel(float cosine, float eta) {
    const float c = clamp(cosine, 0.0f, 1.0f);
    const float squared = 1.0f - (1.0f - c * c) / (eta * eta);
    if (squared <= 0.0f) return 1.0f;  // Total reflection
    const float behind = sqrt(squared);
    const float parallel = (eta * c - behind) / (eta * c + behind);
    const float perpendicular = (c - eta * behind) / (c + eta * behind);
    return 0.5f * (parallel * parallel + perpendicular * perpendicular);
}

// For an index of refraction of 1.5: 0.04 from the front
float coatingFresnel(float cosine) {
    return glassFresnel(cosine, 1.5f);
}

vec3 metalFresnel(vec3 color, float cosine) {
    const float m = clamp(1.0f - cosine, 0.0f, 1.0f);
    const float m2 = m * m;
    return color + (vec3(1.0f) - color) * (m2 * m2 * m);
}

// Reflected by the microfacets, coating and metal together
vec3 specularFresnel(Surface surface, float cosine) {
    return mix(vec3(surface.specular * coatingFresnel(cosine)), metalFresnel(surface.albedo, cosine), surface.metallic);
}

// What the coating lets through on the way in and out, so that a white surface reflects everything (Ashikhmin and Shirley)
vec3 matteReflection(Surface surface, float cosToViewer, float cosToLight) {
    const float through = (1.0f - surface.specular * coatingFresnel(cosToViewer)) * (1.0f - surface.specular * coatingFresnel(cosToLight)) /
                          (1.0f - surface.specular * COATING_AVERAGE);
    return surface.albedo * ((1.0f - surface.metallic) * through / PATH_PI);
}

// Share of the microfacets that is not hidden by others, as seen from one direction (Smith)
float microfacetShadowing(float alpha, float cosine) {
    return 2.0f * cosine / (cosine + sqrt(alpha * alpha + (1.0f - alpha * alpha) * cosine * cosine));
}

// Probability of a microfacet normal, among those seen from toViewer
float microfacetDensity(float alpha, vec3 normal, vec3 halfway, vec3 toViewer, float cosToViewer) {
    const float cosine = dot(normal, halfway);
    if (cosine <= 0.0f) return 0.0f;
    const vec3 sine = cross(normal, halfway);  // More precise than 1 - cosine * cosine
    const float a2 = alpha * alpha;
    const float d = a2 * cosine * cosine + dot(sine, sine);
    return a2 / (PATH_PI * d * d) * microfacetShadowing(alpha, cosToViewer) * max(dot(toViewer, halfway), 0.0f) / cosToViewer;
}

// Chance to sample the microfacets instead of the matte base, by what each reflects
float specularChance(Surface surface, float cosToViewer) {
    const vec3 weights = vec3(0.2126f, 0.7152f, 0.0722f);
    const float specular = dot(specularFresnel(surface, cosToViewer), weights);
    const float matte = dot(surface.albedo, weights) * (1.0f - surface.metallic) * (1.0f - surface.specular * coatingFresnel(cosToViewer));
    if (specular <= 0.0f) return 0.0f;
    if (matte <= 0.0f) return 1.0f;
    return clamp(specular / (specular + matte), 0.1f, 0.9f);
}

// Reflected light per incoming light, including the cosine. density is the probability of sampleSurface()
// to choose the direction, per solid angle.
vec3 evaluateSurface(Surface surface, vec3 toViewer, vec3 toLight, OUT(float) density) {
    density = 0.0f;
    const float cosToViewer = dot(surface.normal, toViewer);
    const float cosToLight = dot(surface.normal, toLight);
    if (cosToViewer <= 0.0f || cosToLight <= 0.0f) return vec3(0.0f);

    const float chance = specularChance(surface, cosToViewer);
    density = (1.0f - chance) * cosToLight / PATH_PI;
    vec3 reflected = matteReflection(surface, cosToViewer, cosToLight) * cosToLight;
    if (chance > 0.0f) {
        const float alpha = surface.roughness * surface.roughness;
        const vec3 halfway = normalize(toViewer + toLight);
        const float cosHalfway = max(dot(toViewer, halfway), 1e-6f);
        const float visible = microfacetDensity(alpha, surface.normal, halfway, toViewer, cosToViewer) / (4.0f * cosHalfway);
        density += chance * visible;

        // Light can be hidden on the way in and on the way out, which are not independent
        const float g1 = microfacetShadowing(alpha, cosToViewer);
        const float g2 = microfacetShadowing(alpha, cosToLight);
        reflected += specularFresnel(surface, cosHalfway) * (visible * g2 / (g1 + g2 - g1 * g2));
    }
    // The triangle decides what is behind the surface, whatever its normals say
    return dot(surface.geometricNormal, toLight) > 0.0f ? reflected : vec3(0.0f);
}

// A microfacet normal that is visible from toViewer (Dupuy and Benyoub, "Sampling Visible GGX Normals with Spherical Caps")
vec3 sampleMicrofacet(float alpha, vec3 normal, vec3 toViewer, INOUT(uint) state) {
    const vec3 tangent = fromNormalSpace(vec3(1.0f, 0.0f, 0.0f), normal);
    const vec3 bitangent = fromNormalSpace(vec3(0.0f, 1.0f, 0.0f), normal);
    const vec3 v = normalize(vec3(alpha * dot(toViewer, tangent), alpha * dot(toViewer, bitangent), dot(toViewer, normal)));

    const float angle = 2.0f * PATH_PI * randomFloat(state);
    const float z = (1.0f - randomFloat(state)) * (1.0f + v.z) - v.z;
    const float radius = sqrt(clamp(1.0f - z * z, 0.0f, 1.0f));
    const vec3 h = vec3(radius * cos(angle), radius * sin(angle), z) + v;
    return normalize(alpha * h.x * tangent + alpha * h.y * bitangent + max(h.z, 1e-7f) * normal);
}

// A direction that the surface reflects light from, and how much of it, divided by the density.
// Returns false if there is none.
bool sampleSurface(Surface surface, vec3 toViewer, INOUT(uint) state, OUT(vec3) toLight, OUT(vec3) weight, OUT(float) density) {
    const float chance = specularChance(surface, dot(surface.normal, toViewer));
    if (randomFloat(state) < chance) {
        const vec3 halfway = sampleMicrofacet(surface.roughness * surface.roughness, surface.normal, toViewer, state);
        toLight = normalize(2.0f * dot(toViewer, halfway) * halfway - toViewer);
    } else {
        toLight = sampleCosine(surface.normal, state);
    }
    const vec3 reflected = evaluateSurface(surface, toViewer, toLight, density);
    weight = density > 0.0f ? reflected / density : vec3(0.0f);
    return weight.x > 0.0f || weight.y > 0.0f || weight.z > 0.0f;
}

// ============================================================================
// Glass and mirrors. Their light comes from one direction, or nearly, so only sampling finds it.
// Needs in Surface:
//   bool mirror     Perfectly smooth metal
//   bool glass      And then:
//   float eta       Index of refraction of the glass
//   bool thin       A whole sheet, which does not bend light
//   bool outside    The ray comes from outside of the glass
// ============================================================================

// Smoother glass is perfectly smooth
const float SMOOTHEST = 0.04f;

vec3 sampleMirror(Surface surface, vec3 toViewer, OUT(vec3) weight) {
    const float cosine = dot(surface.normal, toViewer);
    weight = metalFresnel(surface.albedo, cosine);
    return normalize(2.0f * cosine * surface.normal - toViewer);
}

// Part of the light that a sheet reflects, with all the reflections inside
float sheetReflection(float fresnel) {
    return 2.0f * fresnel / (1.0f + fresnel);
}

// Reflected part, if glass did not bend light. Leaving a flat piece reflects as much as entering it.
float straightReflection(Surface surface, vec3 toViewer) {
    const float fresnel = glassFresnel(abs(dot(surface.normal, toViewer)), surface.eta);
    return surface.thin ? sheetReflection(fresnel) : fresnel;
}

// Reflected or refracted, at random. scale is how much radiance changes by being spread over another angle behind
// the surface, and is not in the weight.
vec3 sampleGlass(Surface surface, vec3 toViewer, INOUT(uint) state, OUT(vec3) weight, OUT(float) scale) {
    scale = 1.0f;
    weight = vec3(1.0f);
    const bool rough = surface.roughness > SMOOTHEST && !surface.thin;
    const float alpha = surface.roughness * surface.roughness;
    const vec3 halfway = rough ? sampleMicrofacet(alpha, surface.normal, toViewer, state) : surface.normal;
    const float cosine = max(dot(halfway, toViewer), 0.0f);
    const float eta = surface.outside || surface.thin ? surface.eta : 1.0f / surface.eta;
    float fresnel = glassFresnel(cosine, eta);
    if (surface.thin) fresnel = sheetReflection(fresnel);

    vec3 direction = normalize(2.0f * cosine * halfway - toViewer);
    if (randomFloat(state) >= fresnel) {
        weight = surface.albedo;
        if (surface.thin) return -toViewer;
        const float behind = sqrt(max(1.0f - (1.0f - cosine * cosine) / (eta * eta), 0.0f));
        direction = normalize((cosine / eta - behind) * halfway - toViewer / eta);
        scale = 1.0f / (eta * eta);
    }
    // What other microfacets block on the way out
    if (rough) weight = weight * microfacetShadowing(alpha, max(abs(dot(surface.normal, direction)), 1e-6f));
    return direction;
}
