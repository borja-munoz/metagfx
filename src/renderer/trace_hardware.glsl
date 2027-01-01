// ============================================================================
// src/renderer/trace_hardware.glsl
// Hardware path of trace.glsl, for a HardwareRayTracingScene
// ============================================================================
#extension GL_EXT_ray_query : require

layout(binding = TRACE_BINDING) uniform accelerationStructureEXT traceScene;

// No variable here may be called "ray": SPIRV-Cross uses the Metal type of that name.

// hit is only valid if this returns true
bool traceClosest(Ray traced, out Hit hit) {
    if (!traceIsFinite(traced.origin) || !traceIsFinite(traced.direction)) return false;  // Not allowed by Vulkan
    rayQueryEXT query;
    rayQueryInitializeEXT(query, traceScene, gl_RayFlagsOpaqueEXT, 0xFF,
                          traced.origin, traced.tMin, traced.direction, traced.tMax);
    while (rayQueryProceedEXT(query)) {}
    if (rayQueryGetIntersectionTypeEXT(query, true) != gl_RayQueryCommittedIntersectionTriangleEXT) return false;

    hit.t = rayQueryGetIntersectionTEXT(query, true);
    hit.mesh = uint(rayQueryGetIntersectionGeometryIndexEXT(query, true));
    hit.triangle = uint(rayQueryGetIntersectionPrimitiveIndexEXT(query, true));
    hit.instance = uint(rayQueryGetIntersectionInstanceCustomIndexEXT(query, true));
    hit.barycentrics = rayQueryGetIntersectionBarycentricsEXT(query, true);
    hit.frontFace = rayQueryGetIntersectionFrontFaceEXT(query, true);
    return true;
}

bool traceFirst(Ray traced, uint mask) {
    if (!traceIsFinite(traced.origin) || !traceIsFinite(traced.direction)) return false;
    rayQueryEXT query;
    rayQueryInitializeEXT(query, traceScene, gl_RayFlagsOpaqueEXT | gl_RayFlagsTerminateOnFirstHitEXT, mask,
                          traced.origin, traced.tMin, traced.direction, traced.tMax);
    while (rayQueryProceedEXT(query)) {}
    return rayQueryGetIntersectionTypeEXT(query, true) != gl_RayQueryCommittedIntersectionNoneEXT;
}

// Whether anything is hit. Faster than traceClosest(), since it stops at the first hit.
bool traceAny(Ray traced) {
    return traceFirst(traced, 0xFF);
}

// The same, without the meshes that do not block light. HardwareRayTracingScene sets the masks.
bool traceShadow(Ray traced) {
    return traceFirst(traced, 1);
}
