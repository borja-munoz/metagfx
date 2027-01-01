#include "Test.h"
#include "TestGeometry.h"
#include "metagfx/scene/SceneBVH.h"

#include <glm/gtc/matrix_transform.hpp>

using namespace metagfx;
using namespace metagfx::test;

namespace {

std::vector<SceneBVH::MeshView> Views(const std::vector<Geometry>& meshes) {
    std::vector<SceneBVH::MeshView> views;
    for (const Geometry& mesh : meshes) views.push_back({ mesh.vertices, mesh.indices });
    return views;
}

// Moved, rotated, stretched unevenly, and mirrored about half of the time
glm::mat4 RandomTransform(Random& random) {
    glm::mat4 matrix = glm::translate(glm::mat4(1.0f), random.Vec3(-4.0f, 4.0f));
    matrix = glm::rotate(matrix, random.Float(-3.0f, 3.0f), glm::normalize(random.Vec3(-1.0f, 1.0f)));
    glm::vec3 scale = random.Vec3(0.3f, 2.0f);
    if (random.Float(0.0f, 1.0f) < 0.5f) scale.x = -scale.x;
    return glm::scale(matrix, scale);
}

std::vector<glm::mat4> RandomTransforms(Random& random, int count) {
    std::vector<glm::mat4> transforms;
    for (int i = 0; i < count; ++i) transforms.push_back(RandomTransform(random));
    return transforms;
}

std::vector<Geometry> SomeMeshes(Random& random) {
    return { TriangleSoup(random, 100, 0.5f), Geometry(), Grid(random, 8, 0.1f), Sphere(8, 12) };
}

glm::vec3 TransformPoint(const glm::mat4& matrix, const glm::vec3& point) {
    return glm::vec3(matrix * glm::vec4(point, 1.0f));
}

// Tests every triangle of every instance in world space, without any of SceneBVH's own steps
bool WorldBruteForce(const std::vector<Geometry>& meshes, const std::vector<glm::mat4>& transforms,
                     const Ray& ray, SceneRayHit& hit) {
    float closest = ray.tMax;
    bool found = false;
    for (uint32 i = 0; i < transforms.size(); ++i) {
        for (uint32 m = 0; m < meshes.size(); ++m) {
            Geometry world = meshes[m];
            for (Vertex& vertex : world.vertices) vertex.position = TransformPoint(transforms[i], vertex.position);
            Ray limited = ray;
            limited.tMax = closest;
            RayHit candidate;
            if (!BruteForce(world, limited, candidate)) continue;
            const bool mirrored = glm::determinant(glm::mat3(transforms[i])) < 0.0f;
            closest = candidate.t;
            hit = { candidate.t, m, candidate.triangle, i, candidate.barycentrics, candidate.frontFace != mirrored };
            found = true;
        }
    }
    return found;
}

} // namespace

TEST(SceneBVH_MatchesWorldSpaceBruteForce) {
    Random random;
    const std::vector<Geometry> meshes = SomeMeshes(random);
    const std::vector<glm::mat4> transforms = RandomTransforms(random, 12);
    SceneBVH scene;
    scene.Build(Views(meshes), transforms);
    CHECK(scene.GetInstances().size() == 3 * transforms.size());  // The empty mesh has none

    constexpr int RAYS = 2000;
    int hits = 0, disagreements = 0;
    for (int i = 0; i < RAYS; ++i) {
        const glm::vec3 origin = random.Vec3(-6.0f, 6.0f);
        Ray ray = MakeRay(origin, random.Vec3(-3.0f, 3.0f) - origin);
        if (i % 3 == 1) ray.tMax = random.Float(0.2f, 1.0f);
        if (i % 3 == 2) ray.tMin = random.Float(0.2f, 1.0f);

        SceneRayHit expected, actual;
        const bool expectHit = WorldBruteForce(meshes, transforms, ray, expected);
        const bool hit = scene.Intersect(ray, actual);
        CHECK(scene.Occluded(ray) == hit);
        // The two sides round differently, so a ray can pass on different sides of an edge
        if (hit != expectHit || (hit && std::abs(actual.t - expected.t) > 1e-4f)) {
            ++disagreements;
            continue;
        }
        if (!hit) continue;
        ++hits;
        if (actual.mesh != expected.mesh || actual.triangle != expected.triangle || actual.instance != expected.instance) {
            ++disagreements;
            continue;
        }
        CHECK(actual.frontFace == expected.frontFace);
        CHECK(glm::length(actual.barycentrics - expected.barycentrics) < 1e-2f);
    }
    CHECK(hits > RAYS / 4);
    CHECK(disagreements <= 2);
}

TEST(SceneBVH_IdentityMatchesMeshBVH) {
    Random random;
    const std::vector<Geometry> meshes{ TriangleSoup(random, 500, 0.4f) };
    SceneBVH scene;
    scene.Build(Views(meshes));
    BVH mesh;
    mesh.Build(meshes[0].vertices, meshes[0].indices);
    for (int i = 0; i < 1000; ++i) {
        const glm::vec3 origin = random.Vec3(-2.0f, 2.0f);
        const Ray ray = MakeRay(origin, random.Vec3(-1.0f, 1.0f) - origin);
        RayHit expected;
        SceneRayHit actual;
        const bool hit = mesh.Intersect(ray, expected);
        CHECK(scene.Intersect(ray, actual) == hit);
        if (hit) CHECK(actual.t == expected.t && actual.triangle == expected.triangle && actual.instance == 0);
    }
}

TEST(SceneBVH_Surface) {
    Random random;
    std::vector<Geometry> meshes = SomeMeshes(random);
    // Normals and UVs that are easy to predict from the position
    for (Geometry& mesh : meshes) {
        for (Vertex& vertex : mesh.vertices) {
            vertex.normal = glm::vec3(0.0f);
            vertex.texCoord = glm::vec2(vertex.position.x + 2.0f * vertex.position.y, vertex.position.z);
        }
    }
    for (Vertex& vertex : meshes[3].vertices) vertex.normal = vertex.position;  // The sphere's own normals
    const std::vector<glm::mat4> transforms = RandomTransforms(random, 10);
    SceneBVH scene;
    scene.Build(Views(meshes), transforms);

    int hits = 0, sphereHits = 0;
    for (int i = 0; i < 2000; ++i) {
        const glm::vec3 origin = random.Vec3(-6.0f, 6.0f);
        const Ray ray = MakeRay(origin, random.Vec3(-3.0f, 3.0f) - origin);
        SceneRayHit hit;
        if (!scene.Intersect(ray, hit)) continue;
        ++hits;
        const SurfacePoint surface = scene.GetSurface(hit, Views(meshes)[hit.mesh]);
        CHECK(glm::length(surface.position - ray.At(hit.t)) < 1e-3f);

        const glm::mat4 inverse = glm::inverse(transforms[hit.instance]);
        const glm::vec3 local = TransformPoint(inverse, surface.position);
        CHECK(glm::length(surface.texCoord - glm::vec2(local.x + 2.0f * local.y, local.z)) < 1e-3f);

        // Perpendicular to the triangle's edges, and pointing at the ray's origin on front faces
        const Geometry& mesh = meshes[hit.mesh];
        glm::vec3 p[3];
        for (int k = 0; k < 3; ++k) {
            p[k] = TransformPoint(transforms[hit.instance],
                                  mesh.vertices[mesh.indices[3 * hit.triangle + static_cast<uint32>(k)]].position);
        }
        CHECK(std::abs(glm::length(surface.geometricNormal) - 1.0f) < 1e-4f);
        CHECK(std::abs(glm::dot(surface.geometricNormal, glm::normalize(p[1] - p[0]))) < 1e-2f);
        CHECK(std::abs(glm::dot(surface.geometricNormal, glm::normalize(p[2] - p[0]))) < 1e-2f);
        CHECK((glm::dot(surface.geometricNormal, ray.direction) < 0.0f) == hit.frontFace);

        if (hit.mesh == 3) {
            // A stretched sphere's normal is the gradient of |inverse * p|^2
            const glm::vec3 gradient = glm::transpose(glm::mat3(inverse)) * local;
            CHECK(glm::length(surface.normal - glm::normalize(gradient)) < 1e-2f);
            ++sphereHits;
        } else {
            CHECK(surface.normal == surface.geometricNormal);  // No vertex normals
        }
    }
    CHECK(hits > 500 && sphereHits > 50);
}

TEST(SceneBVH_SetTransforms) {
    Random random;
    const std::vector<Geometry> meshes = SomeMeshes(random);
    const std::vector<glm::mat4> transforms = RandomTransforms(random, 5);
    SceneBVH moved, fresh;
    moved.Build(Views(meshes), RandomTransforms(random, 9));
    moved.SetTransforms(transforms);
    fresh.Build(Views(meshes), transforms);
    CHECK(moved.GetInstances().size() == fresh.GetInstances().size());

    for (int i = 0; i < 1000; ++i) {
        const glm::vec3 origin = random.Vec3(-6.0f, 6.0f);
        const Ray ray = MakeRay(origin, random.Vec3(-3.0f, 3.0f) - origin);
        SceneRayHit a, b;
        const bool hit = moved.Intersect(ray, a);
        CHECK(hit == fresh.Intersect(ray, b));
        if (hit) CHECK(a.t == b.t && a.mesh == b.mesh && a.triangle == b.triangle && a.instance == b.instance);
    }

    moved.SetTransforms({});
    SceneRayHit hit;
    CHECK(moved.IsEmpty() && !moved.Intersect(MakeRay({ 0, 0, 5 }, { 0, 0, -1 }), hit));
}

// Large scale differences and coordinates far from the origin
// The same as leaving out the meshes that do not block light
TEST(SceneBVH_Shadowed) {
    Random random;
    const Geometry soup = TriangleSoup(random, 200, 0.3f), glass = TriangleSoup(random, 200, 0.3f), empty;
    std::vector<glm::mat4> transforms;
    for (int i = 0; i < 5; ++i) transforms.push_back(glm::translate(glm::mat4(1.0f), random.Vec3(-1.0f, 1.0f)));

    SceneBVH scene, blockers;
    scene.Build({ { glass.vertices, glass.indices, false }, { soup.vertices, soup.indices } }, transforms);
    blockers.Build({ { empty.vertices, empty.indices }, { soup.vertices, soup.indices } }, transforms);

    int shadowed = 0, occluded = 0;
    for (int i = 0; i < 5000; ++i) {
        const Ray ray = MakeRay(random.Vec3(-2.0f, 2.0f), random.Vec3(-1.0f, 1.0f));
        CHECK(scene.Shadowed(ray) == blockers.Occluded(ray));
        shadowed += scene.Shadowed(ray);
        occluded += scene.Occluded(ray);
    }
    CHECK(shadowed > 100 && shadowed < occluded - 100);
}

TEST(SceneBVH_FarAndScaled) {
    Random random;
    const std::vector<Geometry> meshes{ Sphere(20, 30) };
    for (float scale : { 0.001f, 1.0f, 1000.0f }) {
        for (float distance : { 0.0f, 100.0f, 10000.0f }) {
            const glm::vec3 center = distance * glm::vec3(1.0f, -0.5f, 0.25f);
            SceneBVH scene;
            scene.Build(Views(meshes), { glm::scale(glm::translate(glm::mat4(1.0f), center), glm::vec3(scale)) });
            // Float positions this far away cannot resolve such a small sphere
            if (scale < 1e-5f * distance) continue;
            for (int i = 0; i < 200; ++i) {
                const glm::vec3 away = glm::normalize(random.Vec3(-1.0f, 1.0f));
                const Ray ray = MakeRay(center + 5.0f * scale * away, -away);
                SceneRayHit hit;
                CHECK(scene.Intersect(ray, hit));
                CHECK(std::abs(hit.t - 4.0f * scale) < 0.03f * scale + 1e-6f * distance);
            }
        }
    }
}

TEST(SceneBVH_InvalidInput) {
    Random random;
    SceneBVH scene;
    SceneRayHit hit;
    const Ray ray = MakeRay({ 0, 0, 5 }, { 0, 0, -1 });
    CHECK(scene.IsEmpty() && !scene.Intersect(ray, hit) && !scene.Occluded(ray));
    scene.Build({});
    CHECK(scene.IsEmpty() && scene.GetBounds().IsEmpty() && !scene.Occluded(ray));

    const std::vector<Geometry> meshes{ Sphere(8, 12) };
    const float nan = std::numeric_limits<float>::quiet_NaN();
    scene.Build(Views(meshes), { glm::scale(glm::mat4(1.0f), glm::vec3(1, 0, 1)), glm::mat4(nan), glm::mat4(1.0f) });
    CHECK(scene.GetInstances().size() == 1);
    CHECK(scene.Intersect(ray, hit) && hit.instance == 2);

    const BVHStats stats = scene.GetStats();
    CHECK(stats.triangles == scene.GetMeshes()[0].GetTriangles().size());
    CHECK(stats.nodes == scene.GetMeshes()[0].GetNodes().size() + 1);
}

TEST(SceneBVH_ManyInstances) {
    Random random;
    const std::vector<Geometry> meshes{ Sphere(6, 8) };
    std::vector<glm::mat4> transforms;
    for (int x = 0; x < 40; ++x) {
        for (int z = 0; z < 40; ++z) {
            transforms.push_back(glm::translate(glm::mat4(1.0f), glm::vec3(3.0f * x, 0.0f, 3.0f * z)));
        }
    }
    transforms.insert(transforms.end(), 100, transforms[0]);  // Copies in the same place
    SceneBVH scene;
    scene.Build(Views(meshes), transforms);
    CHECK(scene.GetNodes().size() == 2 * transforms.size() - 1);

    for (uint32 i = 1; i < 1600; i += 13) {
        const glm::vec3 center(transforms[i][3]);
        SceneRayHit hit;
        CHECK(scene.Intersect(MakeRay(center + glm::vec3(0.1f, 9.0f, 0.1f), { 0, -1, 0 }), hit));
        CHECK(hit.instance == i);
    }
}
