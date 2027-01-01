// ============================================================================
// tests/PathTracerTests.cpp
// Scenes whose brightness is known
// ============================================================================
#include "Test.h"
#include "TestGeometry.h"
#include "metagfx/renderer/PathTracer.h"
#include "metagfx/renderer/SkyLight.h"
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
                              const std::vector<glm::mat4>& transforms = { glm::mat4(1.0f) },
                              const PathTracerLighting& lighting = {}) {
    std::vector<SceneBVH::MeshView> meshes;
    std::vector<const Material*> materials;
    for (const Object& object : objects) {
        meshes.push_back({ object.geometry.vertices, object.geometry.indices });
        materials.push_back(&object.material);
    }
    SceneBVH bvh;
    bvh.Build(meshes, transforms);
    return PathTracer(bvh, meshes, materials, transforms, lighting).Render(camera, settings);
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

// Inside an evenly glowing sphere, a surface looks as bright as the share of light that it reflects
TEST(PathTracer_WhiteObject) {
    Material glow = Matte(glm::vec3(0.0f), glm::vec3(1.0f));
    Geometry room = Sphere(12, 24);
    for (Vertex& vertex : room.vertices) vertex.position *= 10.0f;
    Camera camera(3.0f, 1.0f, 0.001f, 1000.0f);
    camera.SetPosition(glm::vec3(0.0f, 2.0f, 4.0f));
    camera.LookAt(glm::vec3(0.0f));
    for (const float metallic : { 0.0f, 1.0f }) {
        Material white(glm::vec3(1.0f), 0.1f, metallic);
        for (const auto strategy : { PathTracerSettings::Strategy::Both, PathTracerSettings::Strategy::OnlySurfaces }) {
            const auto image = Render({ { Square(1.0f, 0.0f, 1.0f), white }, { room, glow } }, camera,
                                      { .width = 32, .height = 32, .samples = 64, .strategy = strategy });
            CHECK(Near(Average(image), glm::vec3(0.99f), 0.02f));
        }
    }
}

// A glowing texture over a glossy floor, and some objects in between
TEST(PathTracer_Strategies) {
    Random random;
    auto image = CreateRef<Image>();
    image->width = image->height = 4;
    image->srgb = true;
    for (uint32 i = 0; i < 64; ++i) image->pixels.push_back(static_cast<uint8>(i % 12 < 4 ? 0 : 255 - i));
    Material lamp = Matte(glm::vec3(0.2f), glm::vec3(4.0f, 3.0f, 2.0f));
    lamp.SetMap(MaterialTextureFlags::HasEmissiveMap, { nullptr, image });
    Geometry light = Square(0.6f, 1.0f, -1.0f);
    for (Vertex& vertex : light.vertices) vertex.texCoord = glm::vec2(vertex.position) * 0.8f + 0.3f;

    for (const float metallic : { 0.0f, 1.0f }) {
        const Material floor(glm::vec3(0.7f, 0.5f, 0.3f), 0.5f, metallic);
        const std::vector<Object> objects = { { Square(2.0f, 0.0f, 1.0f), floor }, { light, lamp },
                                              { TriangleSoup(random, 20, 0.3f), Matte(glm::vec3(0.6f)) } };
        const Camera camera = LookingAlong(glm::vec3(2.0f, 0.5f, 0.8f), glm::vec3(0.0f));
        PathTracerSettings settings{ .width = 48, .height = 48, .samples = 256 };
        const glm::vec3 expected = Average(Render(objects, camera, settings));
        CHECK(expected.x > 0.05f);
        settings.strategy = PathTracerSettings::Strategy::OnlyLights;
        CHECK(Near(Average(Render(objects, camera, settings)), expected, 0.01f));
        settings.strategy = PathTracerSettings::Strategy::OnlySurfaces;
        CHECK(Near(Average(Render(objects, camera, settings)), expected, 0.02f));
    }
}

// Every pixel of a sky is as large, and is where the mapping says
TEST(PathTracer_SkyMapping) {
    Random random;
    glm::dvec3 sum(0.0);
    constexpr int STEPS = 200;
    for (int i = 0; i < STEPS * STEPS; ++i) {
        const glm::vec3 direction = SkyLight::GetDirection((glm::vec2(i % STEPS, i / STEPS) + 0.5f) / float(STEPS));
        CHECK(std::abs(glm::length(direction) - 1.0f) < 1e-4f);
        sum += direction * direction / float(STEPS * STEPS);
    }
    CHECK(Near(sum, glm::vec3(1.0f / 3.0f), 1e-3f));
    // The upper half is in the middle, and x grows to the right
    CHECK(SkyLight::GetDirection(glm::vec2(0.5f)).z > 0.999f);
    CHECK(SkyLight::GetDirection(glm::vec2(0.001f)).z < -0.99f);
    CHECK(SkyLight::GetDirection(glm::vec2(1.0f, 0.5f)).x > 0.999f);
    CHECK(SkyLight::GetDirection(glm::vec2(0.5f, 1.0f)).y > 0.999f);
}

// An even sky, and one with a small bright spot, over a glossy floor with objects
TEST(PathTracer_Sky) {
    Random random;
    const glm::mat3 rotation(glm::rotate(glm::mat4(1.0f), 1.0f, glm::vec3(0.3f, 0.5f, 0.2f)));
    const Camera camera = LookingAlong(glm::vec3(2.0f, 0.5f, 0.8f), glm::vec3(0.0f));
    PathTracerSettings settings{ .width = 32, .height = 32, .samples = 256 };

    std::vector<glm::vec3> pixels(16 * 16, glm::vec3(1.0f, 2.0f, 3.0f));
    PathTracerLighting lighting{ .sky = CreateRef<SkyLight>(16, pixels, rotation) };
    const Object white{ TriangleSoup(random, 20, 0.5f), Matte(glm::vec3(1.0f)) };
    CHECK(Near(Average(Render({ white }, camera, settings, { glm::mat4(1.0f) }, lighting)), pixels[0], 0.01f));

    // The sky is looked up by the direction in the light's space
    for (uint32 i = 0; i < 256; ++i) pixels[i] = SkyLight::GetDirection((glm::vec2(i % 16, i / 16) + 0.5f) / 16.0f) + 1.0f;
    const auto direct = Render({ white }, LookingAlong(glm::vec3(100.0f), glm::vec3(200.0f)), settings, { glm::mat4(1.0f) },
                               { .sky = CreateRef<SkyLight>(16, pixels, rotation) });
    CHECK(Near(direct[32 * 16 + 16], rotation * glm::normalize(glm::vec3(1.0f)) + 1.0f, 0.05f));

    std::fill(pixels.begin(), pixels.end(), glm::vec3(0.1f));
    const glm::vec3 above = rotation * glm::normalize(glm::vec3(0.3f, 0.2f, 1.0f));
    for (uint32 i = 0; i < 256; ++i) {
        const glm::vec3 direction = SkyLight::GetDirection((glm::vec2(i % 16, i / 16) + 0.5f) / 16.0f);
        if (glm::dot(direction, above) > 0.97f) pixels[i] = glm::vec3(50.0f, 40.0f, 20.0f);
    }
    lighting.sky = CreateRef<SkyLight>(16, pixels, rotation);
    for (const float metallic : { 0.0f, 1.0f }) {
        const Object floor{ Square(20.0f, 0.0f, 1.0f), Material(glm::vec3(0.7f, 0.5f, 0.3f), 0.5f, metallic) };
        settings.strategy = PathTracerSettings::Strategy::Both;
        const glm::vec3 expected = Average(Render({ floor, white }, camera, settings, { glm::mat4(1.0f) }, lighting));
        CHECK(expected.x > 0.2f);
        settings.strategy = PathTracerSettings::Strategy::OnlyLights;
        CHECK(Near(Average(Render({ floor, white }, camera, settings, { glm::mat4(1.0f) }, lighting)), expected, 0.015f));
        settings.strategy = PathTracerSettings::Strategy::OnlySurfaces;
        settings.samples = 1024;
        CHECK(Near(Average(Render({ floor, white }, camera, settings, { glm::mat4(1.0f) }, lighting)), expected, 0.025f));
        settings.samples = 256;
    }
}

// Directional, point and spot lights are as bright as in the other views
TEST(PathTracer_SmallLights) {
    Camera camera(0.5f, 1.0f, 0.001f, 1000.0f);  // A tiny part of the floor
    camera.SetPosition(glm::vec3(1.0f, 0.0f, 0.5f));
    camera.LookAt(glm::vec3(0.0f));
    const glm::vec3 albedo(0.6f), color(1.0f, 0.5f, 0.2f);
    const Object floor{ Square(5.0f, 0.0f, 1.0f), Matte(albedo) };
    const PathTracerSettings settings{ .width = 32, .height = 32, .samples = 64 };
    const float pi = 3.14159265f;

    DirectionalLight sun(glm::vec3(0.0f, 0.6f, -0.8f), color, 3.0f);
    PointLight bulb(glm::vec3(0.0f, 0.0f, 2.0f), 4.0f, color, 5.0f);
    SpotLight spot(glm::vec3(0.0f, 0.0f, 2.0f), glm::vec3(0.0f, 0.0f, -1.0f), 10.0f, 20.0f, 4.0f, color, 5.0f);
    SpotLight away(glm::vec3(0.0f, 0.0f, 2.0f), glm::vec3(0.0f, 1.0f, -1.0f), 10.0f, 20.0f, 4.0f, color, 5.0f);
    AreaLight area(glm::vec3(0.0f, 0.0f, 1.0f), glm::vec3(0.0f, 0.0f, -1.0f), 1.0f, false, color, 5.0f);  // Stands for a mesh
    const glm::vec3 fromSun = albedo / pi * color * 3.0f * 0.8f;
    const glm::vec3 fromBulb = albedo / pi * color * 5.0f / (1.0f + 0.09f * 2.0f + 4.0f / 16.0f);
    const auto render = [&](const std::vector<const Light*>& lights, const std::vector<Object>& objects) {
        PathTracerLighting lighting;
        for (const Light* light : lights) {
            lighting.lights.push_back(light->ToGPUData());
            lighting.shapes.push_back(light->ToGPUShape());
        }
        return Average(Render(objects, camera, settings, { glm::mat4(1.0f) }, lighting));
    };
    CHECK(Near(render({ &sun }, { floor }), fromSun, 0.01f));
    CHECK(Near(render({ &bulb }, { floor }), fromBulb, 0.01f));
    CHECK(Near(render({ &spot }, { floor }), fromBulb, 0.01f));
    CHECK(render({ &away, &area }, { floor }) == glm::vec3(0.0f));
    CHECK(Near(render({ &sun, &away, &bulb, &area, &spot }, { floor }), fromSun + 2.0f * fromBulb, 0.01f));

    // The size gives soft shadows: this edge hides half of the light, and the brightness stays the same without it
    bulb.SetSize(0.5f);
    CHECK(Near(render({ &bulb }, { floor }), fromBulb, 0.02f));
    Geometry cover = Square(1.0f, 1.0f, 1.0f);
    for (Vertex& vertex : cover.vertices) vertex.position.x += 1.0f;
    CHECK(Near(render({ &bulb }, { floor, { cover, Matte(glm::vec3(0.0f)) } }), 0.5f * fromBulb, 0.04f));
    bulb.SetSize(0.0f);
    cover.vertices[0].position.x = cover.vertices[3].position.x = -1.0f;
    CHECK(render({ &bulb }, { floor, { cover, Matte(glm::vec3(0.0f)) } }) == glm::vec3(0.0f));
}
