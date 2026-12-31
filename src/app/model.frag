#version 450

// Compiled three times by compile_model_shader.sh: with shadow maps, and with ray-traced shadows
// (TRACE_SHADOWS) on both paths of trace.glsl
#ifdef TRACE_SHADOWS
#extension GL_GOOGLE_include_directive : require
#endif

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
    vec2 padding1;       //  8 bytes (offset 24)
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

// Light data structure (64 bytes, matches CPU struct)
struct LightData {
    vec4 positionAndType;    // xyz=position, w=type (0=dir, 1=point, 2=spot, 3=area)
    vec4 directionAndRange;  // xyz=direction, w=range (area: surface; xyz=0 shines everywhere)
    vec4 colorAndIntensity;  // rgb=color, w=intensity
    vec4 spotAngles;         // x=innerAngle, y=outerAngle, z=attConst, w=attLinear (area: x=1 if both sides shine)
};

#ifdef TRACE_SHADOWS
// All zero = a single point
struct LightShape {
    vec4 halfU;  // xyz = center to the edge of a rectangle, w = radius of a sphere, instead of a rectangle
    vec4 halfV;  // xyz = center to the other edge
};
#endif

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

// Constants
const int LIGHT_TYPE_DIRECTIONAL = 0;
const int LIGHT_TYPE_POINT = 1;
const int LIGHT_TYPE_SPOT = 2;
const int LIGHT_TYPE_AREA = 3;
const float PI = 3.14159265359;
const float NORMAL_BIAS_SCALE = 3.0;  // Relative to the shadow bias

// The vertex normal, on the side of the surface that the camera sees. Set by main().
vec3 surfaceNormal;

// How much of a flat area light's surface faces a point: 1.0 = all, 0.0 = it shines away from it
float areaLightFacing(LightData light, vec3 toLight) {
    vec3 normal = light.directionAndRange.xyz;
    if (dot(normal, normal) == 0.0) return 1.0;
    float facing = -dot(normal, toLight);
    return light.spotAngles.x > 0.0 ? abs(facing) : max(facing, 0.0);
}

#ifdef TRACE_SHADOWS
#include "light_shadow.glsl"
#endif

// ============================================================================
// PBR Utility Functions
// ============================================================================

// Normal Distribution Function (GGX/Trowbridge-Reitz)
// Describes the distribution of microfacet normals
float DistributionGGX(vec3 N, vec3 H, float roughness) {
    float a = roughness * roughness;
    float a2 = a * a;
    float NdotH = max(dot(N, H), 0.0);
    float NdotH2 = NdotH * NdotH;

    float denom = (NdotH2 * (a2 - 1.0) + 1.0);
    denom = PI * denom * denom;

    return a2 / max(denom, 0.0001);
}

// Geometry Function (Smith's Schlick-GGX)
// Describes self-shadowing of microfacets
float GeometrySchlickGGX(float NdotV, float roughness) {
    float r = (roughness + 1.0);
    float k = (r * r) / 8.0;  // Direct lighting

    float denom = NdotV * (1.0 - k) + k;
    return NdotV / max(denom, 0.0001);
}

float GeometrySmith(vec3 N, vec3 V, vec3 L, float roughness) {
    float NdotV = max(dot(N, V), 0.0);
    float NdotL = max(dot(N, L), 0.0);
    float ggx1 = GeometrySchlickGGX(NdotV, roughness);
    float ggx2 = GeometrySchlickGGX(NdotL, roughness);

    return ggx1 * ggx2;
}

// Fresnel Function (Fresnel-Schlick approximation)
// Describes how much light is reflected vs. refracted
vec3 FresnelSchlick(float cosTheta, vec3 F0) {
    return F0 + (1.0 - F0) * pow(clamp(1.0 - cosTheta, 0.0, 1.0), 5.0);
}

// Fresnel-Schlick with roughness for IBL
vec3 FresnelSchlickRoughness(float cosTheta, vec3 F0, float roughness) {
    return F0 + (max(vec3(1.0 - roughness), F0) - F0) * pow(clamp(1.0 - cosTheta, 0.0, 1.0), 5.0);
}

// ============================================================================
// Tone Mapping
// ============================================================================

// ACES Filmic Tone Mapping
// High-quality tone mapping curve used in film production
// Handles HDR values gracefully and provides better color reproduction
vec3 toneMapACES(vec3 color) {
    const float a = 2.51;
    const float b = 0.03;
    const float c = 2.43;
    const float d = 0.59;
    const float e = 0.14;
    return clamp((color * (a * color + b)) / (color * (c * color + d) + e), 0.0, 1.0);
}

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

    // glTF uses OpenGL convention (Y-up), so no flip needed
    // tangentNormal.y = -tangentNormal.y;  // Uncomment for DirectX-style normal maps

    // Calculate TBN matrix on-the-fly using screen-space derivatives
    vec3 Q1 = dFdx(worldPos);
    vec3 Q2 = dFdy(worldPos);
    vec2 st1 = dFdx(texCoord);
    vec2 st2 = dFdy(texCoord);

    vec3 N = normalize(worldNormal);
    vec3 T = normalize(Q1 * st2.t - Q2 * st1.t);
    vec3 B = -normalize(cross(N, T));
    mat3 TBN = mat3(T, B, N);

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

// ============================================================================
// PBR Lighting Calculation
// ============================================================================

// Calculate PBR lighting contribution from a single light using Cook-Torrance BRDF
vec3 calculatePBRLighting(LightData light, vec3 fragPos, vec3 normal, vec3 viewDir,
                          vec3 albedo, float roughness, float metallic, float shadowFactor) {
    int lightType = int(light.positionAndType.w);
    vec3 lightColor = light.colorAndIntensity.rgb * light.colorAndIntensity.w;

    // Compute light direction and attenuation
    vec3 lightDir;
    float attenuation = 1.0;

    if (lightType == LIGHT_TYPE_DIRECTIONAL) {
        // Directional light (parallel rays)
        lightDir = normalize(-light.directionAndRange.xyz);
        // No attenuation for directional lights

    } else if (lightType == LIGHT_TYPE_POINT) {
        // Point light (omnidirectional)
        vec3 lightPos = light.positionAndType.xyz;
        vec3 lightToFrag = fragPos - lightPos;
        float distance = length(lightToFrag);
        lightDir = normalize(-lightToFrag);

        // Attenuation: 1 / (constant + linear * d + quadratic * d^2)
        float range = light.directionAndRange.w;
        float attConst = light.spotAngles.z;
        float attLinear = light.spotAngles.w;
        float attQuadratic = 1.0 / (range * range);
        attenuation = 1.0 / (attConst + attLinear * distance + attQuadratic * distance * distance);

    } else if (lightType == LIGHT_TYPE_SPOT) {
        // Spot light (cone)
        vec3 lightPos = light.positionAndType.xyz;
        vec3 lightToFrag = fragPos - lightPos;
        float distance = length(lightToFrag);
        lightDir = normalize(-lightToFrag);

        // Distance attenuation (same as point light)
        float range = light.directionAndRange.w;
        float attConst = light.spotAngles.z;
        float attLinear = light.spotAngles.w;
        float attQuadratic = 1.0 / (range * range);
        float distAttenuation = 1.0 / (attConst + attLinear * distance + attQuadratic * distance * distance);

        // Cone attenuation (smooth falloff between inner and outer angles)
        vec3 spotDir = normalize(light.directionAndRange.xyz);
        float theta = dot(lightDir, -spotDir);
        float innerCutoff = cos(light.spotAngles.x);
        float outerCutoff = cos(light.spotAngles.y);
        float epsilon = innerCutoff - outerCutoff;
        float coneAttenuation = clamp((theta - outerCutoff) / epsilon, 0.0, 1.0);

        attenuation = distAttenuation * coneAttenuation;

    } else if (lightType == LIGHT_TYPE_AREA) {
        // Radiance times the angle that the surface covers. The second term only matters nearby,
        // and is exact in front of a disc.
        vec3 toLight = light.positionAndType.xyz - fragPos;
        lightDir = normalize(toLight);
        float surface = light.directionAndRange.w;
        attenuation = surface * areaLightFacing(light, lightDir) / max(dot(toLight, toLight) + surface / PI, 1e-8);
    }

    // Calculate radiance
    vec3 radiance = lightColor * attenuation;

    // Cook-Torrance BRDF
    vec3 N = normal;
    vec3 V = viewDir;
    vec3 L = lightDir;
    vec3 H = normalize(V + L);

    // Calculate F0 (surface reflection at zero incidence)
    // Dielectrics (non-metals): ~0.04 (4% reflection)
    // Metals: use albedo color (absorb diffuse, reflect albedo as specular)
    vec3 F0 = vec3(0.04);
    F0 = mix(F0, albedo, metallic);

    // Cook-Torrance BRDF components
    float NDF = DistributionGGX(N, H, roughness);   // Normal Distribution
    float G = GeometrySmith(N, V, L, roughness);    // Geometry shadowing/masking
    vec3 F = FresnelSchlick(max(dot(H, V), 0.0), F0); // Fresnel reflection

    // Specular component (Cook-Torrance)
    vec3 numerator = NDF * G * F;
    float denominator = 4.0 * max(dot(N, V), 0.0) * max(dot(N, L), 0.0) + 0.0001;
    vec3 specular = numerator / denominator;

    // Energy conservation: kS + kD = 1.0
    vec3 kS = F;  // Specular reflection ratio (Fresnel)
    vec3 kD = vec3(1.0) - kS;  // Diffuse reflection ratio
    kD *= 1.0 - metallic;  // Metallic surfaces have no diffuse reflection

    // Lambert diffuse BRDF
    float NdotL = max(dot(N, L), 0.0);

    // Final lighting contribution: (diffuse + specular) * radiance * NdotL * shadow
    return (kD * albedo / PI + specular) * radiance * NdotL * shadowFactor;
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

    // Calculate F0 (surface reflection at zero incidence)
    // For dielectrics, F0 is typically 0.04
    // For metals, F0 is the albedo color
    vec3 F0 = mix(vec3(0.04), albedo, metallic);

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
            lightShadow = traceLightShadow(i, fragPosition, N, surfaceNormal);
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
            lightShadow
        );
    }

    // ============================================================================
    // Image-Based Lighting (IBL)
    // ============================================================================

    // Declare IBL variables for debug visualization
    vec3 ambient;
    vec3 diffuseIBL = vec3(0.0);
    vec3 specularIBL = vec3(0.0);
    vec3 irradiance = vec3(0.0);
    vec3 prefilteredColor = vec3(0.0);
    vec2 brdf = vec2(0.0);

    if (pushConstants.enableIBL != 0u) {
        // IBL enabled: use environment maps for realistic ambient lighting

        // Reflection vector for specular IBL
        vec3 R = reflect(-V, N);

        // --- Diffuse IBL (Irradiance) ---
        // Sample irradiance map with the normal direction
        irradiance = texture(irradianceMap, N).rgb;

        // Calculate diffuse component
        // kD represents the refracted light (diffuse)
        // For energy conservation: kD = 1 - kS (where kS is Fresnel)
        vec3 F = FresnelSchlickRoughness(NdotV, F0, roughness);
        vec3 kD = (1.0 - F) * (1.0 - metallic); // Metals have no diffuse

        diffuseIBL = kD * irradiance * albedo / PI;

        // --- Specular IBL (Prefiltered Environment + BRDF LUT) ---
        // Sample prefiltered environment map based on roughness
        const float MAX_REFLECTION_LOD = 5.0; // Number of mip levels - 1
        float lod = roughness * MAX_REFLECTION_LOD;
        prefilteredColor = textureLod(prefilteredMap, R, lod).rgb;

        // Sample BRDF integration map (split-sum approximation)
        brdf = texture(brdfLUT, vec2(NdotV, roughness)).rg;

        // Combine prefiltered color with BRDF
        specularIBL = prefilteredColor * (F * brdf.x + brdf.y);

        // Combine diffuse and specular IBL
        // Scale by user-controlled intensity
        ambient = (diffuseIBL + specularIBL) * pushConstants.iblIntensity;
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

    // Apply exposure control
    color = color * pushConstants.exposure;

    // Apply tone mapping (HDR to LDR)
    // NOTE: Using simple clamp instead of ACES - ACES was causing black artifacts with IBL
    color = clamp(color, 0.0, 1.0);

    // Gamma correction (convert from linear to sRGB)
    color = pow(color, vec3(1.0/2.2));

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

    // IBL components (DEBUG - uncomment to visualize IBL)
    // outColor = vec4(diffuseIBL * 2.0, 1.0); return;    // Diffuse IBL only (scaled 2x for viewing)
    // outColor = vec4(specularIBL, 1.0); return;   // Specular IBL only (prefiltered + BRDF)
    // outColor = vec4(irradiance * 0.5, 1.0); return;    // Raw irradiance map sample (scaled for viewing)
    // outColor = vec4(prefilteredColor * 0.5, 1.0); return; // Raw prefiltered map sample (scaled for viewing)
    // outColor = vec4(vec3(brdf, 0.0), 1.0); return;  // BRDF LUT (RG only)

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
