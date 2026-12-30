#version 450
// ============================================================================
// mirror.frag — Planar mirror surface
//
// Samples the reflection pass with projective texturing. The mapping is
// uv = ndc.xy * 0.5 + 0.5 on every backend: the CPU supplies a reflectionMVP whose
// Y sign matches how that backend stores rendered textures.
// ============================================================================

layout(location = 0) in vec4 fragReflectionCoord;

layout(binding = 1) uniform MirrorParams {
    vec4 tint;       // rgb = reflectance, a = reflectivity (0 = base color only)
    vec4 baseColor;  // Linear color of the surface under the reflection
};

layout(binding = 2) uniform sampler2D reflectionTexture;

layout(location = 0) out vec4 outColor;

void main() {
    vec2 uv = fragReflectionCoord.xy / fragReflectionCoord.w * 0.5 + 0.5;

    // The reflection pass is already gamma corrected, so blend in linear space
    vec3 reflection = pow(texture(reflectionTexture, uv).rgb, vec3(2.2));
    vec3 color = mix(baseColor.rgb, reflection * tint.rgb, tint.a);

    // Opaque: not every backend supports blending
    outColor = vec4(pow(color, vec3(1.0 / 2.2)), 1.0);
}
