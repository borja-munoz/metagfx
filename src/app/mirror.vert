#version 450
// ============================================================================
// mirror.vert — Planar mirror surface
//
// Used for both the floor quad and flat mirror meshes from the scene.
// ============================================================================

layout(location = 0) in vec3 inPosition;

layout(binding = 0) uniform MirrorTransforms {
    mat4 mvp;            // Main camera
    mat4 reflectionMVP;  // Lookup into the reflection texture (see mirror.frag)
};

layout(location = 0) out vec4 fragReflectionCoord;

void main() {
    gl_Position = mvp * vec4(inPosition, 1.0);
    fragReflectionCoord = reflectionMVP * vec4(inPosition, 1.0);
}
