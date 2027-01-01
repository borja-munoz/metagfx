// ============================================================================
// src/renderer/surface.glsl
//
// The surface at a hit, with the values that model.frag uses (RayTracingMaterials.cpp):
//   Surface getSurface(Ray ray, Hit hit)
//   vec3 vertexNormal(Hit hit)
//
// Include trace.glsl first, and define SURFACE_BINDING. Uses seven bindings from there on.
// ============================================================================

struct SurfaceTriangle {
    uint normals[3];
    uint geometricNormal;  // Follows from the order of the vertices
    vec2 texCoords[3];
    uint tangent;  // Direction in which u grows
    float uvSign;  // 1 if u, v and the geometric normal are right-handed, -1 if not. 0 without a tangent.
};

struct SurfaceInstance {
    mat4 objectToWorld;
    mat4 normalMatrix;  // The last element is -1 if the instance is mirrored
};

struct SurfaceTexture {
    uint page;
    uint srgb;  // Selects the array
    uint offset;  // In texels, x in the lower 16 bits
    uint size;
};

struct SurfaceMaterial {
    vec3 albedo;
    float roughness;
    vec3 emissive;
    float metallic;
    uint textureFlags;  // MaterialTextureFlags
    float specular;
    uint padding0, padding1;
    SurfaceTexture textures[6];
};

const uint ALBEDO_MAP = 0u;
const uint NORMAL_MAP = 1u;
const uint METALLIC_MAP = 2u;  // Or the combined one
const uint ROUGHNESS_MAP = 3u;
const uint OCCLUSION_MAP = 4u;
const uint EMISSIVE_MAP = 5u;

// The triangles are words, after the place where each mesh starts
layout(binding = SURFACE_BINDING + 0) uniform sampler2DArray colorPages;
layout(binding = SURFACE_BINDING + 2) uniform sampler2DArray linearPages;
layout(std430, binding = SURFACE_BINDING + 4) readonly buffer SurfaceTriangles { uint surfaceTriangles[]; };
layout(std430, binding = SURFACE_BINDING + 5) readonly buffer SurfaceInstances { SurfaceInstance surfaceInstances[]; };
layout(std430, binding = SURFACE_BINDING + 6) readonly buffer SurfaceMaterials { SurfaceMaterial surfaceMaterials[]; };

struct Surface {
    vec3 position;
    vec3 smoothNormal;  // Without the normal map. Both normals are on the side of the ray's origin.
    vec3 normal;
    vec3 albedo;
    float roughness;
    float metallic;
    float specular;  // Strength of the reflection of non-metals
    float occlusion;
    vec3 emission;
};

vec3 unpackDirection(uint packed) {
    const vec2 p = unpackSnorm2x16(packed);
    vec3 direction = vec3(p, 1.0 - abs(p.x) - abs(p.y));
    const float fold = max(-direction.z, 0.0);
    direction.x += direction.x >= 0.0 ? -fold : fold;
    direction.y += direction.y >= 0.0 ? -fold : fold;
    return normalize(direction);
}

SurfaceTriangle loadTriangle(Hit hit) {
    const uint first = surfaceTriangles[hit.mesh] + 12u * hit.triangle;
    SurfaceTriangle triangle;
    triangle.geometricNormal = surfaceTriangles[first + 3u];
    for (uint i = 0u; i < 3u; ++i) {
        triangle.normals[i] = surfaceTriangles[first + i];
        triangle.texCoords[i] = uintBitsToFloat(uvec2(surfaceTriangles[first + 4u + 2u * i],
                                                      surfaceTriangles[first + 5u + 2u * i]));
    }
    triangle.tangent = surfaceTriangles[first + 10u];
    triangle.uvSign = uintBitsToFloat(surfaceTriangles[first + 11u]);
    return triangle;
}

vec3 hitWeights(Hit hit) {
    return vec3(1.0 - hit.barycentrics.x - hit.barycentrics.y, hit.barycentrics);
}

vec3 interpolateNormal(SurfaceTriangle triangle, Hit hit) {
    const vec3 weights = hitWeights(hit);
    const vec3 normal = weights.x * unpackDirection(triangle.normals[0]) + weights.y * unpackDirection(triangle.normals[1]) +
                        weights.z * unpackDirection(triangle.normals[2]);
    return normalize(mat3(surfaceInstances[hit.instance].normalMatrix) * normal);
}

// In world space, on the side that the model says
vec3 vertexNormal(Hit hit) {
    return interpolateNormal(loadTriangle(hit), hit);
}

// Textures repeat. The pages have a border for filtering across the edges.
vec4 sampleSurfaceTexture(SurfaceTexture source, vec2 texCoord) {
    const vec2 offset = vec2(source.offset & 0xFFFFu, source.offset >> 16);
    const vec2 size = vec2(source.size & 0xFFFFu, source.size >> 16);
    const vec2 position = offset + fract(texCoord) * size;
    if (source.srgb != 0u) {
        return textureLod(colorPages, vec3(position / vec2(textureSize(colorPages, 0).xy), float(source.page)), 0.0);
    }
    return textureLod(linearPages, vec3(position / vec2(textureSize(linearPages, 0).xy), float(source.page)), 0.0);
}

vec4 sampleSurfaceMap(Hit hit, uint map, vec2 texCoord) {
    return sampleSurfaceTexture(surfaceMaterials[hit.mesh].textures[map], texCoord);
}

Surface getSurface(Ray ray, Hit hit) {
    const SurfaceTriangle triangle = loadTriangle(hit);
    const vec3 weights = hitWeights(hit);
    const vec2 texCoord = weights.x * triangle.texCoords[0] + weights.y * triangle.texCoords[1] +
                          weights.z * triangle.texCoords[2];
    const uint flags = surfaceMaterials[hit.mesh].textureFlags;

    Surface surface;
    surface.position = ray.origin + hit.t * ray.direction;

    // The triangle decides which side is visible, as in getSurfaceNormal() of model.frag
    const mat4 normalMatrix = surfaceInstances[hit.instance].normalMatrix;
    const vec3 geometricNormal = mat3(normalMatrix) * unpackDirection(triangle.geometricNormal);
    const float side = dot(geometricNormal, ray.direction) > 0.0 ? -1.0 : 1.0;
    const vec3 normal = interpolateNormal(triangle, hit);
    surface.smoothNormal = side * dot(geometricNormal, normal) >= 0.0 ? normal : -normal;
    surface.normal = surface.smoothNormal;

    if ((flags & (1u << 1)) != 0u && triangle.uvSign != 0.0) {
        // Red points to the right in the image, where u grows. Green points up, where v gets smaller.
        const float facing = side * triangle.uvSign * normalMatrix[3][3];
        const vec3 tangent = normalize(mat3(surfaceInstances[hit.instance].objectToWorld) *
                                       unpackDirection(triangle.tangent));
        const vec3 bitangent = -facing * normalize(cross(surface.smoothNormal, tangent));
        const vec3 mapped = sampleSurfaceMap(hit, NORMAL_MAP, texCoord).rgb * 2.0 - 1.0;
        surface.normal = normalize(mat3(tangent, bitangent, surface.smoothNormal) * mapped);
    }

    surface.albedo = (flags & (1u << 0)) != 0u ? sampleSurfaceMap(hit, ALBEDO_MAP, texCoord).rgb
                                               : surfaceMaterials[hit.mesh].albedo;
    if ((flags & (1u << 4)) != 0u) {
        const vec3 combined = sampleSurfaceMap(hit, METALLIC_MAP, texCoord).rgb;
        surface.occlusion = combined.r;
        surface.roughness = combined.g;
        surface.metallic = combined.b;
    } else {
        surface.metallic = (flags & (1u << 2)) != 0u ? sampleSurfaceMap(hit, METALLIC_MAP, texCoord).r
                                                     : surfaceMaterials[hit.mesh].metallic;
        surface.roughness = (flags & (1u << 3)) != 0u ? sampleSurfaceMap(hit, ROUGHNESS_MAP, texCoord).r
                                                      : surfaceMaterials[hit.mesh].roughness;
        surface.occlusion = (flags & (1u << 5)) != 0u ? sampleSurfaceMap(hit, OCCLUSION_MAP, texCoord).r : 1.0;
    }
    surface.roughness = max(surface.roughness, 0.04);
    surface.specular = surfaceMaterials[hit.mesh].specular;

    surface.emission = surfaceMaterials[hit.mesh].emissive;
    if ((flags & (1u << 6)) != 0u) surface.emission *= sampleSurfaceMap(hit, EMISSIVE_MAP, texCoord).rgb;
    return surface;
}
