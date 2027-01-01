// ============================================================================
// src/renderer/shading.glsl
//
// Lights and the reflection of surfaces, for model.frag and trace_view.comp.
// Has no bindings: the shaders pass what they have read.
// ============================================================================

// Light data structure (64 bytes, matches CPU struct)
struct LightData {
    vec4 positionAndType;    // xyz=position, w=type (0=dir, 1=point, 2=spot, 3=area)
    vec4 directionAndRange;  // xyz=direction, w=range (area: surface; xyz=0 shines everywhere)
    vec4 colorAndIntensity;  // rgb=color, w=intensity
    vec4 spotAngles;         // x=innerAngle, y=outerAngle, z=attConst, w=attLinear (area: x=1 if both sides shine)
};

// What ray-traced shadows aim at. All zero = a single point.
struct LightShape {
    vec4 halfU;  // xyz = center to the edge of a rectangle, w = radius of a sphere, instead of a rectangle
    vec4 halfV;  // xyz = center to the other edge
};

// Constants
const int LIGHT_TYPE_DIRECTIONAL = 0;
const int LIGHT_TYPE_POINT = 1;
const int LIGHT_TYPE_SPOT = 2;
const int LIGHT_TYPE_AREA = 3;
const float PI = 3.14159265359;
const float NORMAL_BIAS_SCALE = 3.0;  // Relative to the shadow bias

// How much of a flat area light's surface faces a point: 1.0 = all, 0.0 = it shines away from it
float areaLightFacing(LightData light, vec3 toLight) {
    vec3 normal = light.directionAndRange.xyz;
    if (dot(normal, normal) == 0.0) return 1.0;
    float facing = -dot(normal, toLight);
    return light.spotAngles.x > 0.0 ? abs(facing) : max(facing, 0.0);
}

// ============================================================================
// PBR Utility Functions
// ============================================================================

// Normal Distribution Function (GGX/Trowbridge-Reitz)
// Describes the distribution of microfacet normals
float DistributionGGX(vec3 N, vec3 H, float roughness) {
    float a = roughness * roughness;
    float a2 = a * a;
    float NdotH = max(dot(N, H), 0.0);
    if (NdotH <= 0.0) return 0.0;

    // The same as NdotH^2 * (a2 - 1) + 1. The cross product keeps the highlights of smooth surfaces precise.
    vec3 sine = cross(N, H);
    float denom = a2 * NdotH * NdotH + dot(sine, sine);
    return a2 / max(PI * denom * denom, 1e-12);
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
// PBR Lighting Calculation
// ============================================================================

// Calculate PBR lighting contribution from a single light using Cook-Torrance BRDF.
// specular is the strength of the reflection of non-metals: 1.0 = like plastic, 0.0 = matte
vec3 calculatePBRLighting(LightData light, vec3 fragPos, vec3 normal, vec3 viewDir,
                          vec3 albedo, float roughness, float metallic, float specularStrength, float shadowFactor) {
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
    vec3 F = FresnelSchlick(max(dot(H, V), 0.0), F0) * mix(specularStrength, 1.0, metallic); // Fresnel reflection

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

// Light from the environment maps. irradiance is from the direction of the normal, prefiltered from the
// reflected one at environmentLod(), and brdf from the lookup table at (NdotV, roughness).
float environmentLod(float roughness) {
    return roughness * 5.0;  // Number of mip levels - 1
}

vec3 environmentLight(float NdotV, vec3 albedo, float roughness, float metallic, float specularStrength,
                      vec3 irradiance, vec3 prefiltered, vec2 brdf) {
    // For energy conservation, the diffuse part gets what is not reflected. Metals have none.
    vec3 F0 = mix(vec3(0.04), albedo, metallic);
    float strength = mix(specularStrength, 1.0, metallic);
    vec3 F = FresnelSchlickRoughness(NdotV, F0, roughness);
    vec3 kD = (1.0 - strength * F) * (1.0 - metallic);
    vec3 diffuse = kD * irradiance * albedo / PI;
    vec3 specular = strength * prefiltered * (F * brdf.x + brdf.y);  // Split-sum approximation
    return diffuse + specular;
}

// From linear HDR to what the screen shows
vec3 displayColor(vec3 color, float exposure) {
    return pow(clamp(color * exposure, 0.0, 1.0), vec3(1.0 / 2.2));
}
