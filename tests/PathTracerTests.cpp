// ============================================================================
// tests/PathTracerTests.cpp
// Scenes whose brightness is known
// ============================================================================
#include "Test.h"
#include "TestGeometry.h"
#include "metagfx/renderer/PathTracer.h"
#include "metagfx/scene/Camera.h"
#include "metagfx/scene/Material.h"

#include <cmath>

using namespace metagfx;
using namespace metagfx::test;

namespace {

Material Matte(const glm::vec3& albedo, const glm::vec3& emission = glm::vec3(0.0f)) {
    Material material(albedo, 1.0f, 0.0f);
    material.SetSpecular(0.0f);
    material.SetEmissiveFactor(emission);
    return material;
}

// A square with its normal along z, from -size to size
Geometry Square(float size, float z, float facing) {
    Geometry geometry;
    for (const glm::vec2 corner : { glm::vec2(-1, -1), glm::vec2(1, -1), glm::vec2(1, 1), glm::vec2(-1, 1) }) {
        geometry.vertices.push_back(Vertex(glm::vec3(size * corner, z), glm::vec3(0, 0, facing), glm::vec2(0)));
    }
    geometry.indices = { 0, 1, 2, 0, 2, 3 };
    return geometry;
}

struct Object {
    Geometry geometry;
    Material material;
};

std::vector<glm::vec3> Render(const std::vector<Object>& objects, const Camera& camera, PathTracerSettings settings,
                              const std::vector<glm::mat4>& transforms = { glm::mat4(1.0f) }) {
    std::vector<SceneBVH::MeshView> meshes;
    std::vector<const Material*> materials;
    for (const Object& object : objects) {
        meshes.push_back({ object.geometry.vertices, object.geometry.indices });
        materials.push_back(&object.material);
    }
    SceneBVH bvh;
    bvh.Build(meshes, transforms);
    return PathTracer(bvh, meshes, materials, transforms).Render(camera, settings);
}

glm::vec3 Average(const std::vector<glm::vec3>& image) {
    glm::dvec3 sum(0.0);
    for (const glm::vec3& color : image) sum += color;
    return sum / static_cast<double>(image.size());
}

bool Near(const glm::vec3& actual, const glm::vec3& expected, float tolerance) {
    const bool near = glm::all(glm::lessThanEqual(glm::abs(actual - expected), tolerance * expected));  // False for NaN
    if (!near) {
        std::cout << actual.x << " " << actual.y << " " << actual.z << " instead of " << expected.x << " " << expected.y << " "
                  << expected.z << "\n";
    }
    return near;
}

Camera LookingAlong(const glm::vec3& position, const glm::vec3& target) {
    Camera camera(60.0f, 1.0f, 0.001f, 1000.0f);
    camera.SetPosition(position);
    camera.LookAt(target);
    return camera;
}

} // namespace

// Every wall glows and reflects evenly, so each bounce adds the same share: the sum is emission / (1 - albedo)
TEST(PathTracer_GlowingRoom) {
    const glm::vec3 albedo(0.8f, 0.5f, 0.0f), emission(0.3f, 1.0f, 2.0f);
    // The size must not matter. Triangles of the sphere are seen from the inside.
    for (const float size : { 1.0f, 1000.0f, 0.01f }) {
        const Camera camera = LookingAlong(size * glm::vec3(0.2f, 0.1f, 0.3f), size * glm::vec3(1.0f, 0.4f, -0.3f));
        Object room{ Sphere(12, 24), Matte(albedo, emission) };
        const auto image = Render({ room }, camera, { .width = 32, .height = 32, .samples = 64 }, { glm::scale(glm::mat4(1.0f), glm::vec3(size)) });
        CHECK(Near(Average(image), emission / (1.0f - albedo), 0.02f));
    }
}

// Straight below the center of a square light, where the light that arrives has a formula
TEST(PathTracer_DirectLight) {
    const float half = 0.5f, height = 1.0f;
    const glm::vec3 albedo(0.6f), radiance(5.0f, 2.0f, 1.0f);
    Material lamp = Matte(glm::vec3(0.0f), radiance);
    lamp.SetAreaLight(true, false);
    const double side = std::sqrt(half * half + height * height);
    const double irradiance = 4.0 * half / side * std::atan(half / side);  // For a radiance of 1, by the contour integral
    const glm::vec3 expected = radiance * albedo * static_cast<float>(irradiance / 3.14159265358979);
    PathTracerSettings settings{ .width = 32, .height = 32, .samples = 64, .maxBounces = 1 };

    // A tiny part of the floor, seen from the side
    Camera camera(0.5f, 1.0f, 0.001f, 1000.0f);
    camera.SetPosition(glm::vec3(1.0f, 0.0f, 0.5f));
    camera.LookAt(glm::vec3(0.0f));
    const Object floor{ Square(5.0f, 0.0f, 1.0f), Matte(albedo) };
    CHECK(Near(Average(Render({ floor, { Square(half, height, -1.0f), lamp } }, camera, settings)), expected, 0.01f));

    // Mirroring turns the triangles around, but not the side that shines
    const glm::mat4 mirrored = glm::scale(glm::mat4(1.0f), glm::vec3(-1.0f, 1.0f, 1.0f));
    CHECK(Near(Average(Render({ floor, { Square(half, height, -1.0f), lamp } }, camera, settings, { mirrored })), expected, 0.01f));

    // Shining upwards, or behind a wall
    CHECK(Average(Render({ floor, { Square(half, height, 1.0f), lamp } }, camera, settings)) == glm::vec3(0.0f));
    const Object wall{ Square(5.0f, 0.9f * height, 1.0f), Matte(albedo) };
    CHECK(Average(Render({ floor, { Square(half, height, -1.0f), lamp }, wall }, camera, settings)) == glm::vec3(0.0f));
    lamp.SetAreaLight(true, true);
    CHECK(Near(Average(Render({ floor, { Square(half, height, 1.0f), lamp } }, camera, settings)), expected, 0.01f));
}

TEST(PathTracer_Threads) {
    Random random;
    Material lamp = Matte(glm::vec3(0.5f), glm::vec3(3.0f));
    const std::vector<Object> objects = { { TriangleSoup(random, 200, 0.5f), Matte(glm::vec3(0.7f)) },
                                          { TriangleSoup(random, 20, 0.5f), lamp } };
    const Camera camera = LookingAlong(glm::vec3(0.0f, 0.0f, 3.0f), glm::vec3(0.0f));
    PathTracerSettings settings{ .width = 50, .height = 35, .samples = 4, .threads = 1 };
    const auto one = Render(objects, camera, settings);
    settings.threads = 7;
    CHECK(Render(objects, camera, settings) == one);
    CHECK(Average(one).x > 0.0f);
}
