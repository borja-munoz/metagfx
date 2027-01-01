#version 450

// Compiled three times by compile_model_shader.sh: with shadow maps, and with ray-traced shadows
// (TRACE_SHADOWS) on both paths of trace.glsl
#extension GL_GOOGLE_include_directive : require

#include "../renderer/shading.glsl"

// Inputs from vertex shader
layout(location = 0) in vec3 fragPosition;
layout(location = 1) in vec3 fragNormal;
layout(location = 2) in vec2 fragTexCoord;

// Material uniform (48 bytes for std140 alignment)
layout(binding = 1) uniform MaterialUBO {
    vec3 albedo;         // 12 bytes (offset  0)
    float roughness;     //  4 bytes (offset 12)
    float metallic;      //  4 bytes (offset 16)
    uint textureFlags;   //  4 bytes (offset 20)
    float specular;      //  4 bytes (offset 24)
    float padding1;      //  4 bytes (offset 28)
    vec3 emissiveFactor; // 12 bytes (offset 32)
    float padding2;      //  4 bytes (offset 44)
} material;

// PBR texture samplers
layout(binding = 2) uniform sampler2D albedoSampler;
layout(binding = 4) uniform sampler2D normalSampler;
layout(binding = 5) uniform sampler2D metallicSampler;
layout(binding = 6) uniform sampler2D roughnessSampler;
layout(binding = 7) uniform sampler2D aoSampler;

// IBL texture samplers
layout(binding = 8) uniform samplerCube irradianceMap;
layout(binding = 9) uniform samplerCube prefilteredMap;
layout(binding = 10) uniform sampler2D brdfLUT;

// Emissive texture sampler
layout(binding = 11) uniform sampler2D emissiveSampler;

// Shadow map sampler (comparison sampler for PCF)
layout(binding = 12) uniform sampler2DShadow shadowMapSampler;

// Shadow atlas data (must match ShadowUniforms in ShadowMap.h)
const int MAX_SHADOW_TILES = 4;
layout(binding = 13) uniform ShadowUBO {
    mat4 lightSpace[4];   // World space -> tile clip space
    vec4 atlasRect[4];    // xy = offset, zw = size, in atlas UVs
    ivec4 lightIndex;     // Light drawn in each tile, -1 = unused
    float bias;           // World-space distance
    int debugTile;        // Tile shown by the debug modes, or light with TRACE_SHADOWS, -1 = all
} shadow;

// Light buffer (binding = 3)
// Vulkan/Metal: Uniform buffer with std140 layout
// WebGPU: Storage buffer with std430 layout (handled by buffer type in C++)
// CRITICAL: Must match CPU struct exactly - uint lightCount + uint padding1/2/3
layout(binding = 3, std140) uniform LightBuffer {
    uint lightCount;
    uint padding1;
    uint padding2;
    uint padding3;
    LightData lights[16];
#ifdef TRACE_SHADOWS
    LightShape shapes[16];
#endif
} lightBuffer;

// Uniform buffer for camera position, material flags, exposure, and IBL toggle
// (converted from push constants for WebGPU compatibility)
layout(binding = 14) uniform PushConstants {
    vec4 cameraPosition;
    float splitX;     // In pixels: lights in tracedLights use rays from here on, and shadow maps before it
    float exposure;
    uint enableIBL;  // 0 = disabled, 1 = enabled
    float iblIntensity;  // IBL contribution multiplier
    uint shadowDebugMode;  // 0 = off, 1 = shadow factor, 2 = normals, 3 = tile coordinates
    uint enableShadows;  // 0 = disabled, 1 = enabled
#ifdef TRACE_SHADOWS
    uint tracedLights;  // One bit per light whose shadows are traced. The others use their atlas tile, if any.
    uint shadowRays;  // Per light with a size, 0 = one to its center
#endif
    vec4 ambientLight;  // rgb = flat ambient, used when IBL is off
    vec4 clipPlane;  // Reflection pass: discard where dot(plane, position) < 0 (all zero = off)
} pushConstants;

// Output color
layout(location = 0) out vec4 outColor;

// The vertex normal, on the side of the surface that the camera sees. Set by main().
vec3 surfaceNormal;

#ifdef TRACE_SHADOWS
#define TRACE_BINDING 15
#include "../renderer/trace.glsl"
#include "../renderer/light_shadow.glsl"
#endif

// ============================================================================
// Normals
// ============================================================================

// Surfaces are lit on both sides, as in PBRT, and some scenes have normals that point away from
// the camera. The triangle decides which side is visible: near the outline of a smooth mesh the
// vertex normal alone can point away from the camera on the right side too.
vec3 getSurfaceNormal(vec3 toCamera) {
    vec3 triangleNormal = cross(dFdx(fragPosition), dFdy(fragPosition));
    bool sameSide = dot(triangleNormal, fragNormal) * dot(triangleNormal, toCamera) >= 0.0;
    return sameSide ? fragNormal : -fragNormal;
}

// Convert tangent-space normal from map to world-space
// Uses derivative-based TBN matrix calculation (no need for tangent vertex attributes)
vec3 getNormalFromMap(vec2 texCoord, vec3 worldPos, vec3 worldNormal) {
    // Sample tangent-space normal from texture
    vec3 tangentNormal = texture(normalSampler, texCoord).rgb;
    tangentNormal = tangentNormal * 2.0 - 1.0;  // Transform from [0,1] to [-1,1]

    // How the position and the texture coordinates change from pixel to pixel
    vec3 Q1 = dFdx(worldPos);
    vec3 Q2 = dFdy(worldPos);
    vec2 st1 = dFdx(texCoord);
    vec2 st2 = dFdy(texCoord);
    float area = st1.s * st2.t - st2.s * st1.t;
    vec3 N = normalize(worldNormal);
    if (area == 0.0) return N;

    // Red points to the right in the image, where u grows. Green points up, where v gets smaller.
    vec3 right = (Q1 * st2.t - Q2 * st1.t) * sign(area);
    vec3 up = (Q1 * st2.s - Q2 * st1.s) * sign(area);
    vec3 T = normalize(right);
    vec3 B = normalize(cross(N, T));
    mat3 TBN = mat3(T, dot(B, up) < 0.0 ? -B : B, N);

    return normalize(TBN * tangentNormal);
}

// ============================================================================
// Shadow Mapping with PCF
// ============================================================================

// Position in a shadow tile: xy = tile UV, z = depth. Returns false if outside the tile.
bool projectToTile(int tile, vec3 fragPos, out vec3 coords) {
    LightData light = lightBuffer.lights[shadow.lightIndex[tile]];

    vec3 toLight = int(light.positionAndType.w) == LIGHT_TYPE_DIRECTIONAL
        ? -light.directionAndRange.xyz
        : normalize(light.positionAndType.xyz - fragPos);

    // Move toward the light to prevent acne, and along the normal at grazing angles, where
    // coarse meshes with smooth normals would shadow themselves. Doing this in world space
    // gives the same result for orthographic and perspective depth.
    vec3 normal = surfaceNormal * inversesqrt(max(dot(surfaceNormal, surfaceNormal), 1e-8));
    float grazing = 1.0 - clamp(dot(normal, toLight), 0.0, 1.0);
    vec3 biasedPos = fragPos + shadow.bias * (toLight + NORMAL_BIAS_SCALE * grazing * normal);
    vec4 clip = shadow.lightSpace[tile] * vec4(biasedPos, 1.0);

    coords = vec3(0.0);
    if (clip.w <= 0.0) {
        return false;  // Behind a spot light
    }

    coords = clip.xyz / clip.w;
    coords.xy = coords.xy * 0.5 + 0.5;
    // Surfaces beyond the far plane can still be shadowed by casters in front of it
    coords.z = clamp(coords.z, 0.0, 1.0);

    return all(greaterThanEqual(coords.xy, vec2(0.0))) && all(lessThanEqual(coords.xy, vec2(1.0)));
}

// Shadow factor of one tile with 3x3 PCF: 0.0 = fully shadowed, 1.0 = fully lit
float calculateShadow(int tile, vec3 fragPos) {
    vec3 coords;
    if (!projectToTile(tile, fragPos, coords)) {
        return 1.0;
    }

    // Keep the kernel and its bilinear footprint inside the tile
    vec4 rect = shadow.atlasRect[tile];
    vec2 texelSize = 1.0 / vec2(textureSize(shadowMapSampler, 0));
    vec2 minUV = rect.xy + 0.5 * texelSize;
    vec2 maxUV = rect.xy + rect.zw - 0.5 * texelSize;
    vec2 center = rect.xy + coords.xy * rect.zw;

    // An explicit LOD has no derivatives, so WGSL allows it inside branches and loops
    float sum = 0.0;
    for (int y = -1; y <= 1; y++) {
        for (int x = -1; x <= 1; x++) {
            vec2 uv = clamp(center + vec2(x, y) * texelSize, minUV, maxUV);
            sum += textureLod(shadowMapSampler, vec3(uv, coords.z), 0.0);
        }
    }
    return sum / 9.0;
}

void main() {
    surfaceNormal = getSurfaceNormal(pushConstants.cameraPosition.xyz - fragPosition);

    // Reflection pass: hide geometry behind the mirror
    if (dot(pushConstants.clipPlane, vec4(fragPosition, 1.0)) < 0.0) {
        discard;
    }

    // Sample albedo (texture or material property)
    vec3 albedo;
    if ((material.textureFlags & (1u << 0)) != 0u) {  // HasAlbedoMap
        albedo = texture(albedoSampler, fragTexCoord).rgb;
    } else {
        albedo = material.albedo;
    }

    // Sample normal map (texture or vertex normal)
    vec3 N;
    if ((material.textureFlags & (1u << 1)) != 0u) {  // HasNormalMap
        N = getNormalFromMap(fragTexCoord, fragPosition, surfaceNormal);
    } else {
        N = normalize(surfaceNormal);
    }

    // Sample metallic, roughness, and AO based on texture flags
    float metallic;
    float roughness;
    float ao;

    if ((material.textureFlags & (1u << 4)) != 0u) {  // HasMetallicRoughnessMap (glTF)
        // glTF 2.0 standard: R=AO, G=roughness, B=metallic
        vec3 mrSample = texture(metallicSampler, fragTexCoord).rgb;
        ao = mrSample.r;
        roughness = mrSample.g;
        metallic = mrSample.b;
    } else {
        // Separate textures or material properties
        if ((material.textureFlags & (1u << 2)) != 0u) {  // HasMetallicMap
            metallic = texture(metallicSampler, fragTexCoord).r;
        } else {
            metallic = material.metallic;
        }

        if ((material.textureFlags & (1u << 3)) != 0u) {  // HasRoughnessMap
            roughness = texture(roughnessSampler, fragTexCoord).r;
        } else {
            roughness = material.roughness;
        }

        if ((material.textureFlags & (1u << 5)) != 0u) {  // HasAOMap
            ao = texture(aoSampler, fragTexCoord).r;
        } else {
            ao = 1.0;
        }
    }

    // Clamp roughness to prevent artifacts from infinitely sharp specular highlights
    // Minimum value of 0.04 provides reasonable results for smooth surfaces
    roughness = max(roughness, 0.04);

    // Prepare view direction and calculate base reflectivity
    vec3 V = normalize(pushConstants.cameraPosition.xyz - fragPosition);
    float NdotV = max(dot(N, V), 0.0);

#ifdef TRACE_SHADOWS
    bool useRays = gl_FragCoord.x >= pushConstants.splitX;
#else
    const bool useRays = false;
#endif

    // One shadow factor per atlas tile
    float shadowFactors[4] = float[4](1.0, 1.0, 1.0, 1.0);
    if (pushConstants.enableShadows != 0u && !useRays) {
        for (int tile = 0; tile < MAX_SHADOW_TILES; tile++) {
            if (shadow.lightIndex[tile] >= 0) {
                shadowFactors[tile] = calculateShadow(tile, fragPosition);
            }
        }
    }
#ifdef TRACE_SHADOWS
    float debugShadow = 1.0;  // The darkest of the lights selected for the debug mode
#endif

    // Accumulate lighting from all lights using PBR
    vec3 Lo = vec3(0.0);
    for (uint i = 0u; i < lightBuffer.lightCount && i < 16u; i++) {
        float lightShadow = 1.0;
        for (int tile = 0; tile < MAX_SHADOW_TILES; tile++) {
            if (shadow.lightIndex[tile] == int(i)) {
                lightShadow = shadowFactors[tile];
            }
        }
#ifdef TRACE_SHADOWS
        if (useRays && (pushConstants.tracedLights & (1u << i)) != 0u) {
            lightShadow = traceLightShadow(lightBuffer.lights[i], lightBuffer.shapes[i], fragPosition, N, surfaceNormal,
                                           shadow.bias, pushConstants.shadowRays, uvec2(gl_FragCoord.xy), i);
        }
        if (shadow.debugTile < 0 || shadow.debugTile == int(i)) {
            debugShadow = min(debugShadow, lightShadow);
        }
#endif

        Lo += calculatePBRLighting(
            lightBuffer.lights[i],
            fragPosition,
            N,
            V,
            albedo,
            roughness,
            metallic,
            material.specular,
            lightShadow
        );
    }

    // ============================================================================
    // Image-Based Lighting (IBL)
    // ============================================================================

    vec3 ambient;
    if (pushConstants.enableIBL != 0u) {
        // IBL enabled: use environment maps for realistic ambient lighting
        vec3 irradiance = texture(irradianceMap, N).rgb;
        vec3 prefiltered = textureLod(prefilteredMap, reflect(-V, N), environmentLod(roughness)).rgb;
        vec2 brdf = texture(brdfLUT, vec2(NdotV, roughness)).rg;
        ambient = environmentLight(NdotV, albedo, roughness, metallic, material.specular, irradiance, prefiltered, brdf) *
                  pushConstants.iblIntensity;
    } else {
        // IBL disabled: flat ambient, from the sky's average color if the scene has one
        ambient = pushConstants.ambientLight.rgb * albedo * ao;
    }

    // Final color: IBL ambient + direct lighting
    vec3 color = ambient + Lo;

    // ============================================================================
    // EMISSIVE CONTRIBUTION
    // ============================================================================
    // Emissive light is self-illumination and is added AFTER lighting but BEFORE tone mapping
    // This ensures emissive materials can "bloom" in HDR and appear to glow
    vec3 emissive = vec3(0.0);
    if ((material.textureFlags & (1u << 6)) != 0u) {  // HasEmissiveMap
        emissive = texture(emissiveSampler, fragTexCoord).rgb * material.emissiveFactor;
    } else {
        emissive = material.emissiveFactor;
    }
    color += emissive;

    // NOTE: Using simple clamp instead of ACES - ACES was causing black artifacts with IBL
    color = displayColor(color, pushConstants.exposure);

    // ============================================================================
    // DEBUG VISUALIZATION MODES
    // Uncomment ONE of these lines to visualize different PBR properties
    // ============================================================================

    // Material properties (DEBUG - uncomment to visualize)
    // outColor = vec4(albedo, 1.0);                // Albedo color (base color)
    // outColor = vec4(vec3(metallic), 1.0);        // Metallic map (grayscale)
    // outColor = vec4(vec3(roughness), 1.0);       // Roughness map (grayscale)
    // outColor = vec4(vec3(ao), 1.0);              // Ambient Occlusion (grayscale)

    // Normals (DEBUG - uncomment to visualize)
    // outColor = vec4(N * 0.5 + 0.5, 1.0); return;         // World-space normals as RGB
    // outColor = vec4(normalize(fragNormal) * 0.5 + 0.5, 1.0);  // Vertex normals (before normal map)

    // Lighting components (DEBUG - uncomment to visualize)
    // outColor = vec4(ambient, 1.0); return;       // IBL ambient contribution only
    // outColor = vec4(Lo, 1.0); return;            // Direct lighting only
    // outColor = vec4(color, 1.0); return;         // Color before tone mapping

    // DEBUG: Visualize light count
    // outColor = vec4(vec3(float(lightBuffer.lightCount) / 4.0), 1.0); return;

    // Advanced visualization (DEBUG - uncomment to visualize)
    // outColor = vec4(vec3(max(dot(N, V), 0.0)), 1.0);  // N·V (fresnel term)
    // float avgLight = (Lo.r + Lo.g + Lo.b) / 3.0;
    // outColor = vec4(vec3(avgLight), 1.0);        // Grayscale lighting intensity

    // Shadow debug modes
    if (pushConstants.shadowDebugMode == 1u) {
#ifdef TRACE_SHADOWS
        float factor = debugShadow;
#else
        // Shadow factor of the selected tile, or the darkest of all
        float factor = shadow.debugTile >= 0
            ? shadowFactors[shadow.debugTile]
            : min(min(shadowFactors[0], shadowFactors[1]), min(shadowFactors[2], shadowFactors[3]));
#endif
        outColor = vec4(vec3(factor), 1.0);
        return;
    } else if (pushConstants.shadowDebugMode == 2u) {
        vec3 unitNormal = surfaceNormal * inversesqrt(max(dot(surfaceNormal, surfaceNormal), 1e-8));
        outColor = vec4(unitNormal * 0.5 + 0.5, 1.0);
        return;
    } else if (pushConstants.shadowDebugMode == 3u) {
        // Tile UV and depth; magenta = outside the tile or no light in it
        int tile = max(shadow.debugTile, 0);
        vec3 coords = vec3(0.0);
        bool inside = shadow.lightIndex[tile] >= 0 && projectToTile(tile, fragPosition, coords);
        outColor = vec4(inside ? coords : vec3(1.0, 0.0, 1.0), 1.0);
        return;
    }

    // Final output (default)
    outColor = vec4(color, 1.0);
}
