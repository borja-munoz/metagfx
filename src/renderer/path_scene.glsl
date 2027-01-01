// ============================================================================
// src/renderer/path_scene.glsl
//
// What the files in path/ ask for that is not in surface.glsl: the glowing triangles and the sky
// (RayTracingMaterials::AddLights(), SkyBuffer.cpp). Include surface.glsl and path/sampling.glsl first, and define
// SKY_BINDING.
// ============================================================================

// Five records each: [corner, probability up to here], [edgeU, density], [edgeV, mesh], [normal, triangle],
// [radiance, 1 if it shines on both sides]
const uint LIGHT_RECORDS = 5u;

uint lightTriangleCount() { return lightRecordCount; }

LightTriangle lightTriangle(uint index) {
    const uint record = firstLightRecord + index * LIGHT_RECORDS;
    const vec4 corner = uintBitsToFloat(surfaceRecords[record]);
    const vec4 edgeU = uintBitsToFloat(surfaceRecords[record + 1u]);
    LightTriangle light;
    light.corner = corner.xyz;
    light.edgeU = edgeU.xyz;
    light.edgeV = uintBitsToFloat(surfaceRecords[record + 2u].xyz);
    light.normal = uintBitsToFloat(surfaceRecords[record + 3u].xyz);
    light.radiance = uintBitsToFloat(surfaceRecords[record + 4u].xyz);
    light.cumulative = corner.w;
    light.density = edgeU.w;
    light.twoSided = surfaceRecords[record + 4u].w != 0u;
    return light;
}

vec3 lightRadiance(uint index, vec2 weights) {
    const uint record = firstLightRecord + index * LIGHT_RECORDS;
    const uint mesh = surfaceRecords[record + 2u].w;
    if ((materialRecord(mesh, 2u).x & (1u << 6)) == 0u) return uintBitsToFloat(surfaceRecords[record + 4u].xyz);
    const SurfaceTriangle triangle = loadTriangle(mesh, surfaceRecords[record + 3u].w);
    const vec2 texCoord = (1.0 - weights.x - weights.y) * triangle.texCoords[0] + weights.x * triangle.texCoords[1] +
                          weights.y * triangle.texCoords[2];
    return uintBitsToFloat(materialRecord(mesh, 1u).xyz) * sampleSurfaceMap(mesh, EMISSIVE_MAP, texCoord).rgb;
}

// As SkyTexel in SkyLight.h, without the padding
struct SkyTexel {
    vec3 radiance;
    float density;
    float threshold;
    uint other;
};

layout(std430, binding = SKY_BINDING) readonly buffer Sky {
    vec4 skyFromWorldColumns[3];
    vec4 worldFromSkyColumns[3];
    uint skyPixelsPerSide;
    uint skyPadding[3];
    uint skyWords[];  // Six per texel
};

uint skySize() { return skyPixelsPerSide; }
mat3 skyFromWorld() { return mat3(skyFromWorldColumns[0].xyz, skyFromWorldColumns[1].xyz, skyFromWorldColumns[2].xyz); }
mat3 worldFromSky() { return mat3(worldFromSkyColumns[0].xyz, worldFromSkyColumns[1].xyz, worldFromSkyColumns[2].xyz); }

SkyTexel skyTexel(uint index) {
    const uint first = 6u * index;
    SkyTexel texel;
    texel.radiance = uintBitsToFloat(uvec3(skyWords[first], skyWords[first + 1u], skyWords[first + 2u]));
    texel.density = uintBitsToFloat(skyWords[first + 3u]);
    texel.threshold = uintBitsToFloat(skyWords[first + 4u]);
    texel.other = skyWords[first + 5u];
    return texel;
}
