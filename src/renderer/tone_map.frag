#version 450
#extension GL_GOOGLE_include_directive : require

// Shows a path-traced image on the whole screen (PathTracedView.cpp). It can have fewer pixels than the screen.

#include "shading.glsl"  // displayColor()

layout(std140, binding = 0) uniform Settings {
    uvec2 imageSize;
    vec2 imagePerScreen;  // Pixels of the image for each of the screen
    float exposure;
};
layout(std430, binding = 1) readonly buffer Sums { vec4 sums[]; };  // Linear colors, and the number of samples

layout(location = 0) out vec4 outColor;

vec3 pixelColor(uvec2 pixel) {
    const vec4 sum = sums[pixel.y * imageSize.x + pixel.x];
    return sum.rgb / max(sum.w, 1.0);
}

void main() {
    // Between the centers of four pixels. In full size, this is exactly one.
    const vec2 position = clamp(gl_FragCoord.xy * imagePerScreen - 0.5, vec2(0.0), vec2(imageSize - 1u));
    const uvec2 corner = uvec2(position);
    const uvec2 next = min(corner + 1u, imageSize - 1u);
    const vec2 weight = position - vec2(corner);
    const vec3 color = mix(mix(pixelColor(corner), pixelColor(uvec2(next.x, corner.y)), weight.x),
                           mix(pixelColor(uvec2(corner.x, next.y)), pixelColor(next), weight.x), weight.y);
    outColor = vec4(displayColor(color, exposure), 1.0);
}
