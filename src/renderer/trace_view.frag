#version 450

// Draws the pixels of trace_view.comp

layout(std140, binding = 0) uniform Size {
    uvec2 size;
    uvec2 padding;
};
layout(std430, binding = 1) readonly buffer Pixels { uint pixels[]; };

layout(location = 0) out vec4 outColor;

void main() {
    const uvec2 pixel = min(uvec2(gl_FragCoord.xy), size - 1u);
    outColor = unpackUnorm4x8(pixels[pixel.y * size.x + pixel.x]);
}
