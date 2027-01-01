// ============================================================================
// src/renderer/surface.glsl
//
// The surface at a hit, with the values that model.frag uses (RayTracingMaterials.cpp):
//   Surface getSurface(Ray ray, Hit hit)
//   vec3 vertexNormal(Hit hit)
//
// Include trace.glsl first, and define SURFACE_BINDING. Uses six bindings from there on.
// ============================================================================

struct SurfaceTriangle {
    uint normals[3];
    uint geometricNormal;  // Follows from the order of the vertices
    vec2 texCoords[3];
    uint tangent;  // Direction in which u grows
    float uvSign;  // 1 if u, v and the geometric normal are right-handed, -1 if not. 0 without a tangent.
};

// WebGPU allows few buffers, so one holds instances, materials and glowing triangles, as records of four words:
//   Instance: three columns of the matrix for directions, then of the one for normals. The word after
//             the first column is -1 if the instance is mirrored, otherwise 1
//   Material: albedo and roughness, emission and metallic, [flags, specular, index of refraction, light density], then
//             the textures: [page, 1 for colors or 0 for linear, offset, size], with x in the lower 16 bits
//   Glowing triangle: see path_scene.glsl
const uint INSTANCE_RECORDS = 6u;
const uint MATERIAL_RECORDS = 9u;
const uint FIRST_TEXTURE_RECORD = 3u;

// After the bits of MaterialTextureFlags
const uint MATERIAL_MIRROR = 1u << 16;
const uint MATERIAL_GLASS = 1u << 17;
const uint MATERIAL_THIN = 1u << 18;
const uint MATERIAL_TWO_SIDED = 1u << 19;  // Glows on both sides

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
layout(std430, binding = SURFACE_BINDING + 5) readonly buffer SurfaceRecords {
    uint firstMaterialRecord;  // The instances start at 0
    uint firstLightRecord;
    uint lightRecordCount;  // Glowing triangles
    uint surfacePadding;
    uvec4 surfaceRecords[];
};

struct Surface {
    vec3 position;
    vec3 smoothNormal;  // Without the normal map. Both normals are on the side of the ray's origin.
    vec3 normal;
    vec3 geometricNormal;  // Of the triangle, also on that side
    vec3 albedo;
    float roughness;
    float metallic;
    float specular;  // Strength of the reflection of non-metals
    float occlusion;
    vec3 emission;
    // For the path tracer
    bool shines;  // Lamps can glow on one side only. The other views ignore this, as the rasterizer does.
    float lightDensity;  // Probability to choose a point of this mesh as light, per area
    bool mirror;
    bool glass;
    float eta;  // Index of refraction
    bool thin;
    bool outside;  // Seen from the side of the vertex normals
};

mat3 instanceMatrix(uint instance, uint first) {
    const uint record = instance * INSTANCE_RECORDS + first;
    return mat3(uintBitsToFloat(surfaceRecords[record].xyz), uintBitsToFloat(surfaceRecords[record + 1u].xyz),
                uintBitsToFloat(surfaceRecords[record + 2u].xyz));
}

mat3 directionMatrix(uint instance) { return instanceMatrix(instance, 0u); }
mat3 normalMatrix(uint instance) { return instanceMatrix(instance, 3u); }
float instanceSign(uint instance) { return uintBitsToFloat(surfaceRecords[instance * INSTANCE_RECORDS].w); }

uvec4 materialRecord(uint mesh, uint part) {
    return surfaceRecords[firstMaterialRecord + mesh * MATERIAL_RECORDS + part];
}

vec3 unpackDirection(uint packed) {
    const vec2 p = unpackSnorm2x16(packed);
    vec3 direction = vec3(p, 1.0 - abs(p.x) - abs(p.y));
    const float fold = max(-direction.z, 0.0);
    direction.x += direction.x >= 0.0 ? -fold : fold;
    direction.y += direction.y >= 0.0 ? -fold : fold;
    return normalize(direction);
}

SurfaceTriangle loadTriangle(uint mesh, uint index) {
    const uint first = surfaceTriangles[mesh] + 12u * index;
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
    return normalize(normalMatrix(hit.instance) * normal);
}

// In world space, on the side that the model says
vec3 vertexNormal(Hit hit) {
    return interpolateNormal(loadTriangle(hit.mesh, hit.triangle), hit);
}

// Textures repeat. The pages have a border for filtering across the edges.
vec4 sampleSurfaceMap(uint mesh, uint map, vec2 texCoord) {
    const uvec4 source = materialRecord(mesh, FIRST_TEXTURE_RECORD + map);
    const vec2 offset = vec2(source.z & 0xFFFFu, source.z >> 16);
    const vec2 size = vec2(source.w & 0xFFFFu, source.w >> 16);
    const vec2 position = offset + fract(texCoord) * size;
    if (source.y != 0u) {
        return textureLod(colorPages, vec3(position / vec2(textureSize(colorPages, 0).xy), float(source.x)), 0.0);
    }
    return textureLod(linearPages, vec3(position / vec2(textureSize(linearPages, 0).xy), float(source.x)), 0.0);
}

Surface getSurface(Ray ray, Hit hit) {
    const SurfaceTriangle triangle = loadTriangle(hit.mesh, hit.triangle);
    const vec3 weights = hitWeights(hit);
    const vec2 texCoord = weights.x * triangle.texCoords[0] + weights.y * triangle.texCoords[1] +
                          weights.z * triangle.texCoords[2];
    const vec4 albedoRoughness = uintBitsToFloat(materialRecord(hit.mesh, 0u));
    const vec4 emissionMetallic = uintBitsToFloat(materialRecord(hit.mesh, 1u));
    const uvec4 other = materialRecord(hit.mesh, 2u);
    const uint flags = other.x;

    Surface surface;
    surface.position = ray.origin + hit.t * ray.direction;

    // The triangle decides which side is visible, as in getSurfaceNormal() of model.frag
    const vec3 geometricNormal = normalize(normalMatrix(hit.instance) * unpackDirection(triangle.geometricNormal));
    const float side = dot(geometricNormal, ray.direction) > 0.0 ? -1.0 : 1.0;
    const vec3 normal = interpolateNormal(triangle, hit);
    surface.geometricNormal = side * geometricNormal;
    surface.outside = dot(surface.geometricNormal, normal) >= 0.0;
    surface.smoothNormal = surface.outside ? normal : -normal;
    surface.normal = surface.smoothNormal;

    if ((flags & (1u << 1)) != 0u && triangle.uvSign != 0.0) {
        // Red points to the right in the image, where u grows. Green points up, where v gets smaller.
        const float facing = side * triangle.uvSign * instanceSign(hit.instance);
        const vec3 tangent = normalize(directionMatrix(hit.instance) * unpackDirection(triangle.tangent));
        const vec3 bitangent = -facing * normalize(cross(surface.smoothNormal, tangent));
        const vec3 mapped = sampleSurfaceMap(hit.mesh, NORMAL_MAP, texCoord).rgb * 2.0 - 1.0;
        surface.normal = normalize(mat3(tangent, bitangent, surface.smoothNormal) * mapped);
    }

    surface.albedo = (flags & (1u << 0)) != 0u ? sampleSurfaceMap(hit.mesh, ALBEDO_MAP, texCoord).rgb
                                               : albedoRoughness.rgb;
    if ((flags & (1u << 4)) != 0u) {
        const vec3 combined = sampleSurfaceMap(hit.mesh, METALLIC_MAP, texCoord).rgb;
        surface.occlusion = combined.r;
        surface.roughness = combined.g;
        surface.metallic = combined.b;
    } else {
        surface.metallic = (flags & (1u << 2)) != 0u ? sampleSurfaceMap(hit.mesh, METALLIC_MAP, texCoord).r
                                                     : emissionMetallic.w;
        surface.roughness = (flags & (1u << 3)) != 0u ? sampleSurfaceMap(hit.mesh, ROUGHNESS_MAP, texCoord).r
                                                      : albedoRoughness.w;
        surface.occlusion = (flags & (1u << 5)) != 0u ? sampleSurfaceMap(hit.mesh, OCCLUSION_MAP, texCoord).r : 1.0;
    }
    surface.roughness = max(surface.roughness, 0.04);
    surface.specular = uintBitsToFloat(other.y);

    surface.emission = emissionMetallic.rgb;
    if ((flags & (1u << 6)) != 0u) surface.emission *= sampleSurfaceMap(hit.mesh, EMISSIVE_MAP, texCoord).rgb;

    surface.shines = surface.outside || (flags & MATERIAL_TWO_SIDED) != 0u;
    surface.lightDensity = uintBitsToFloat(other.w);
    surface.mirror = (flags & MATERIAL_MIRROR) != 0u;
    surface.glass = (flags & MATERIAL_GLASS) != 0u;
    surface.eta = uintBitsToFloat(other.z);
    surface.thin = (flags & MATERIAL_THIN) != 0u;
    return surface;
}
