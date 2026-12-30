#version 450

// Shadow map vertex shader - depth-only rendering from a light's point of view

layout(binding = 0) uniform ShadowPassUBO {
    mat4 lightMatrix;  // World space -> the light's clip space
} ubo;

layout(location = 0) in vec3 inPosition;

// Per-instance transform matrix (binding 1, 4 vec4 rows)
layout(location = 3) in vec4 instanceRow0;
layout(location = 4) in vec4 instanceRow1;
layout(location = 5) in vec4 instanceRow2;
layout(location = 6) in vec4 instanceRow3;

void main() {
    mat4 instanceModel = mat4(instanceRow0, instanceRow1, instanceRow2, instanceRow3);
    gl_Position = ubo.lightMatrix * instanceModel * vec4(inPosition, 1.0);
}
