// ============================================================================
// src/renderer/trace_bvh.glsl
// Compute path of trace.glsl, for a ComputeRayTracingScene
// ============================================================================

struct BVHNode {
    vec3 boundsMin;
    uint first;  // Leaf: first triangle or instance. Otherwise: left child; the right one follows it
    vec3 boundsMax;
    uint count;  // 0 for nodes that are not leaves
};

struct BVHTriangle {
    vec3 a;
    uint index;
    vec3 b;
    uint padding0;
    vec3 c;
    uint padding1;
};

struct BVHInstance {
    mat4 worldToObject;
    uint mesh;
    uint instance;
    uint rootNode;
    uint shadowRoot;  // Node where shadow rays start. The same in all instances.
};

layout(std430, binding = TRACE_BINDING + 0) readonly buffer MeshNodes { BVHNode meshNodes[]; };
layout(std430, binding = TRACE_BINDING + 1) readonly buffer MeshTriangles { BVHTriangle meshTriangles[]; };
layout(std430, binding = TRACE_BINDING + 2) readonly buffer InstanceNodes { BVHNode instanceNodes[]; };
layout(std430, binding = TRACE_BINDING + 3) readonly buffer Instances { BVHInstance instances[]; };

// One waiting sibling per level at most: BVH::MAX_DEPTH for the instances and as many for a mesh
const int TRACE_STACK_SIZE = 64;

// WGSL and Metal may assume that there are no infinities, so zeros become tiny values
vec3 traceInverse(vec3 direction) {
    return 1.0 / mix(direction, vec3(1e-20), lessThan(abs(direction), vec3(1e-20)));
}

BVHNode traceNode(bool inMesh, uint index) {
    if (inMesh) return meshNodes[index];
    return instanceNodes[index];
}

bool traceBox(BVHNode node, vec3 origin, vec3 inverseDirection, float tMin, float tMax, out float tEnter) {
    const vec3 a = (node.boundsMin - origin) * inverseDirection;
    const vec3 b = (node.boundsMax - origin) * inverseDirection;
    const vec3 near = min(a, b), far = max(a, b);
    tEnter = max(max(near.x, near.y), max(near.z, tMin));
    // Slightly enlarged to cover rounding
    return tEnter <= min(min(far.x, far.y), min(far.z, tMax)) * 1.0000004;
}

// a.x * b.y - a.y * b.x, with exactly the opposite result for swapped points. Both triangles at an
// edge then agree on its side, even if the compiler fuses operations: WGSL has no "precise".
float traceEdge(vec2 a, vec2 b) {
    const bool ordered = a.x < b.x || (a.x == b.x && a.y < b.y);
    const vec2 first = ordered ? a : b, second = ordered ? b : a;
    precise const float area = first.x * second.y - first.y * second.x;
    return ordered ? area : -area;
}

// Only looks at the instances below rootNode
bool traceBVH(Ray ray, uint rootNode, bool anyHit, out Hit hit) {
    hit = Hit(ray.tMax, 0u, 0u, 0u, vec2(0.0), false);
    // They would hit every box, and going through a whole model for one pixel can hang the GPU
    if (!traceIsFinite(ray.origin) || !traceIsFinite(ray.direction)) return false;
    bool found = false;
    uint hitInstance = 0u;

    // In the space of the current level
    const vec3 worldInverse = traceInverse(ray.direction);
    vec3 origin = ray.origin;
    vec3 inverseDirection = worldInverse;

    // Watertight triangle test: the ray becomes the z axis
    ivec3 axes = ivec3(0, 1, 2);
    vec3 shear = vec3(0.0);

    uint stack[TRACE_STACK_SIZE];
    int stackSize = 0;
    bool inMesh = false;
    int meshStackStart = 0;  // Stack size on entering the mesh
    uint currentInstance = 0u;

    BVHNode node = instanceNodes[rootNode];
    float tEnter;
    if (!traceBox(node, origin, inverseDirection, ray.tMin, hit.t, tEnter)) return false;

    while (true) {
        if (node.count == 0u) {
            const BVHNode left = traceNode(inMesh, node.first), right = traceNode(inMesh, node.first + 1u);
            float tLeft, tRight;
            const bool hitLeft = traceBox(left, origin, inverseDirection, ray.tMin, hit.t, tLeft);
            const bool hitRight = traceBox(right, origin, inverseDirection, ray.tMin, hit.t, tRight);
            if (hitLeft || hitRight) {
                const bool goRight = !hitLeft || (hitRight && tRight < tLeft);
                if (hitLeft && hitRight) stack[stackSize++] = goRight ? node.first : node.first + 1u;
                if (goRight) node = right; else node = left;
                continue;
            }
        } else if (!inMesh) {
            // One instance per leaf
            currentInstance = node.first;
            const mat4 worldToObject = instances[currentInstance].worldToObject;
            const vec3 localOrigin = (worldToObject * vec4(ray.origin, 1.0)).xyz;
            const vec3 direction = (worldToObject * vec4(ray.direction, 0.0)).xyz;
            const vec3 localInverse = traceInverse(direction);
            const BVHNode root = meshNodes[instances[currentInstance].rootNode];
            if (traceBox(root, localOrigin, localInverse, ray.tMin, hit.t, tEnter)) {
                inMesh = true;
                meshStackStart = stackSize;
                origin = localOrigin;
                inverseDirection = localInverse;
                node = root;

                const vec3 size = abs(direction);
                axes.z = size.x > size.y ? (size.x > size.z ? 0 : 2) : (size.y > size.z ? 1 : 2);
                axes.x = (axes.z + 1) % 3;
                axes.y = (axes.x + 1) % 3;
                if (direction[axes.z] < 0.0) axes.xy = axes.yx;
                shear = vec3(direction[axes.x], direction[axes.y], 1.0) / direction[axes.z];
                continue;
            }
        } else {
            for (uint i = node.first; i < node.first + node.count; ++i) {
                const vec3 a = meshTriangles[i].a - origin;
                const vec3 b = meshTriangles[i].b - origin;
                const vec3 c = meshTriangles[i].c - origin;
                const vec2 p = vec2(a[axes.x], a[axes.y]) - shear.xy * a[axes.z];
                const vec2 q = vec2(b[axes.x], b[axes.y]) - shear.xy * b[axes.z];
                const vec2 r = vec2(c[axes.x], c[axes.y]) - shear.xy * c[axes.z];

                const float u = traceEdge(r, q), v = traceEdge(p, r), w = traceEdge(q, p);
                if ((u < 0.0 || v < 0.0 || w < 0.0) && (u > 0.0 || v > 0.0 || w > 0.0)) continue;
                const float determinant = u + v + w;
                if (determinant == 0.0) continue;

                const float t = shear.z * (u * a[axes.z] + v * b[axes.z] + w * c[axes.z]) / determinant;
                if (!(t > ray.tMin && t < hit.t)) continue;
                hit.t = t;
                hit.triangle = meshTriangles[i].index;
                hit.barycentrics = vec2(v, w) / determinant;
                hit.frontFace = determinant > 0.0;
                hitInstance = currentInstance;
                found = true;
                if (anyHit) break;
            }
            if (anyHit && found) break;
        }

        // Next waiting node, which may be outside the mesh
        if (inMesh && stackSize == meshStackStart) {
            inMesh = false;
            origin = ray.origin;
            inverseDirection = worldInverse;
        }
        if (stackSize == 0) break;
        node = traceNode(inMesh, stack[--stackSize]);
    }

    if (found) {
        hit.mesh = instances[hitInstance].mesh;
        hit.instance = instances[hitInstance].instance;
    }
    return found;
}

// hit is only valid if this returns true
bool traceClosest(Ray ray, out Hit hit) {
    return traceBVH(ray, 0u, false, hit);
}

// Whether anything is hit. Faster than traceClosest(), since it stops at the first hit.
bool traceAny(Ray ray) {
    Hit unused;
    return traceBVH(ray, 0u, true, unused);
}

// The same, without the meshes that do not block light
bool traceShadow(Ray ray) {
    const uint rootNode = instances[0].shadowRoot;
    if (rootNode == 0xFFFFFFFFu) return false;
    Hit unused;
    return traceBVH(ray, rootNode, true, unused);
}
