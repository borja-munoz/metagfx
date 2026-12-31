// ============================================================================
// tests/RayTracingTests.cpp
// Ray tracing on every backend of the build, compared with the CPU
// ============================================================================
#include "GPUTest.h"
#include "TestGeometry.h"

#include "metagfx/renderer/RayTracingCheck.h"
#include "metagfx/renderer/RayTracingScene.h"
#include "metagfx/scene/SceneBVH.h"

#include <glm/gtc/matrix_transform.hpp>

using namespace metagfx;
using namespace metagfx::test;

namespace {

// From everywhere in all directions, some parallel to an axis and some with limits
std::vector<Ray> MakeRays(Random& random, int count, float size) {
    std::vector<Ray> rays;
    for (int i = 0; i < count; ++i) {
        glm::vec3 direction = random.Vec3(-1.0f, 1.0f);
        if (i % 8 == 0) direction[i / 8 % 3] = 0.0f;
        if (i % 32 == 0) direction[(i / 8 + 1) % 3] = 0.0f;
        const bool limits = i % 4 == 1;
        rays.push_back(MakeRay(random.Vec3(-size, size), direction, limits ? 0.5f : 0.0f,
                               limits ? 2.0f : std::numeric_limits<float>::infinity()));
    }
    return rays;
}

// Rounding may differ where a ray passes an edge, so a few rays can
void CheckSame(const Ref<rhi::GraphicsDevice>& device, const RayTracingScene& scene, const SceneBVH& bvh,
               const std::vector<Ray>& rays, uint64 allowed) {
    RayTracingComparison result;
    CHECK(CompareWithCPU(device, scene, bvh, rays, result));
    CHECK(result.rays == rays.size());
    CHECK(result.hits > rays.size() / 20 && result.hits < rays.size());
    CHECK(result.hitOrMiss <= allowed);
    CHECK(result.otherDistance <= allowed);
    CHECK(result.side <= allowed);
    CHECK(result.anyHit <= allowed);
    if (result.hitOrMiss + result.otherDistance + result.side + result.anyHit > 0) {
        std::cout << result.ToString() << "\n";
    }
}

} // namespace

GPU_TEST(RayTracing) {
    Random random;
    const Geometry soup = TriangleSoup(random, 3000, 0.2f), grid = Grid(random, 30, 0.2f), empty,
                   sphere = Sphere(24, 48), thin = LongThin(random, 500), one = TriangleSoup(random, 1, 1.0f);
    std::vector<SceneBVH::MeshView> meshes;
    for (const Geometry* geometry : { &soup, &empty, &grid, &sphere, &thin, &one }) {
        meshes.push_back({ geometry->vertices, geometry->indices });
    }

    SceneBVH bvh;
    bvh.Build(meshes);
    const auto scene = RayTracingScene::Create(device, bvh);
    CHECK(scene != nullptr);
    if (!scene) return;
    CHECK(scene->GetMemory() > 0);
    CheckSame(device, *scene, bvh, MakeRays(random, 50000, 2.0f), 5);

    // More copies, rotated, stretched and mirrored
    std::vector<glm::mat4> transforms;
    for (int i = 0; i < 40; ++i) {
        glm::mat4 transform = glm::translate(glm::mat4(1.0f), random.Vec3(-8.0f, 8.0f));
        transform = glm::rotate(transform, random.Float(0.0f, 6.0f), glm::normalize(random.Vec3(0.1f, 1.0f)));
        transforms.push_back(glm::scale(transform, random.Vec3(0.3f, 2.0f) * glm::vec3(i % 3 == 0 ? -1.0f : 1.0f, 1.0f, 1.0f)));
    }
    bvh.SetTransforms(transforms);
    CHECK(scene->SetInstances(bvh));
    CheckSame(device, *scene, bvh, MakeRays(random, 50000, 10.0f), 5);

    // Fewer again
    bvh.SetTransforms({ transforms[3] });
    CHECK(scene->SetInstances(bvh));
    const glm::vec3 center(transforms[3][3]);
    std::vector<Ray> rays = MakeRays(random, 20000, 3.0f);
    for (Ray& ray : rays) ray.origin += center;
    CheckSame(device, *scene, bvh, rays, 5);
}

// No ray may leave a closed mesh between its triangles
GPU_TEST(RayTracingWatertight) {
    Random random;
    const Geometry sphere = Sphere(24, 48);
    SceneBVH bvh;
    bvh.Build({ { sphere.vertices, sphere.indices } });
    const auto scene = RayTracingScene::Create(device, bvh);
    CHECK(scene != nullptr);
    if (!scene) return;

    // Half of them at vertices and midpoints of edges
    std::vector<Ray> rays;
    for (int i = 0; i < 100000; ++i) {
        const glm::vec3 origin = random.Vec3(-0.4f, 0.4f);
        const size_t first = static_cast<size_t>(i) % sphere.vertices.size(), next = first % 3 == 2 ? first - 2 : first + 1;
        const glm::vec3 a = sphere.vertices[first].position, b = sphere.vertices[next].position;
        const glm::vec3 targets[] = { a, 0.5f * (a + b), random.Vec3(-1.0f, 1.0f), random.Vec3(-1.0f, 1.0f) };
        rays.push_back(MakeRay(origin, targets[i % 4] - origin));
    }
    RayTracingComparison result;
    CHECK(CompareWithCPU(device, *scene, bvh, rays, result));
    CHECK(result.hits == rays.size());
    CHECK(result.hitOrMiss == 0);
    CHECK(result.anyHit == 0);
}

GPU_TEST(RayTracingInvalidInput) {
    CHECK(RayTracingScene::Create(device, SceneBVH()) == nullptr);

    Random random;
    const Geometry soup = TriangleSoup(random, 10, 0.5f);
    SceneBVH bvh, other;
    bvh.Build({ { soup.vertices, soup.indices } });
    other.Build({ { soup.vertices, soup.indices }, { soup.vertices, soup.indices } });
    const auto scene = RayTracingScene::Create(device, bvh);
    CHECK(scene != nullptr);
    CHECK(scene && !scene->SetInstances(other));       // Other meshes
    CHECK(scene && !scene->SetInstances(SceneBVH()));  // Nothing left

    RayTracingComparison result;
    CHECK(scene && CompareWithCPU(device, *scene, bvh, {}, result) && result.rays == 0);
}
