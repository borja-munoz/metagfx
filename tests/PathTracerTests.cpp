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

#include <algorithm>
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

Material Glass(float roughness = 0.0f, bool thin = false) {
    Material material(glm::vec3(1.0f), roughness, 0.0f);
    material.SetTransmissive(true);
    material.SetGlass(1.5f, thin);
    return material;
}

std::vector<glm::vec3> Render(const std::vector<Object>& objects, const Camera& camera, PathTracerSettings settings,
                              const std::vector<glm::mat4>& transforms = { glm::mat4(1.0f) },
                              const PathTracerLighting& lighting = {}) {
    std::vector<SceneBVH::MeshView> meshes;
    std::vector<const Material*> materials;
    for (const Object& object : objects) {
        meshes.push_back({ object.geometry.vertices, object.geometry.indices, object.material.BlocksLight() });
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

// Clear glass and mirrors vanish under an even sky, since all light comes from somewhere in it
TEST(PathTracer_GlassUnderEvenSky) {
    const glm::vec3 color(1.0f, 2.0f, 3.0f);
    const PathTracerLighting lighting{ .sky = CreateRef<SkyLight>(8, std::vector<glm::vec3>(64, color), glm::mat3(1.0f)) };
    PathTracerSettings settings{ .width = 32, .height = 32, .samples = 256, .exactGlass = true };
    const Camera camera = LookingAlong(glm::vec3(0.0f, 0.5f, 2.0f), glm::vec3(0.0f));
    Geometry ball = Sphere(24, 48), inner = ball;
    for (Vertex& vertex : inner.vertices) {
        vertex.position *= 0.8f;
        vertex.normal = -vertex.normal;  // Towards the air inside
    }
    Material mirror(glm::vec3(1.0f), 0.0f, 1.0f);
    mirror.SetMirror(true);
    const Object white{ Square(0.4f, 0.0f, 1.0f), Matte(glm::vec3(1.0f)) };
    const auto render = [&](const std::vector<Object>& objects) {
        return Average(Render(objects, camera, settings, { glm::mat4(1.0f) }, lighting));
    };
    CHECK(Near(render({ { ball, Glass() } }), color, 0.01f));
    CHECK(Near(render({ { ball, Glass(0.0f, true) } }), color, 0.01f));
    CHECK(Near(render({ { ball, mirror } }), color, 0.01f));
    CHECK(Near(render({ { ball, Glass() }, { inner, Glass() }, white }), color, 0.03f));  // A hollow ball with something in it
    settings.exactGlass = false;
    CHECK(Near(render({ { ball, Glass() } }), color, 0.01f));  // Seen from the camera, this is the same
}

// Light that goes through a pane, as known from Fresnel's equations: each side reflects 4% at the front
TEST(PathTracer_Pane) {
    const glm::vec3 albedo(0.6f), radiance(5.0f, 2.0f, 1.0f);
    const PathTracerSettings settings{ .width = 32, .height = 32, .samples = 64 };
    const Object front{ Square(5.0f, 1.0f, 1.0f), Glass() }, back{ Square(5.0f, 0.9f, -1.0f), Glass() };
    const Object sheet{ Square(5.0f, 0.95f, 1.0f), Glass(0.0f, true) };
    Camera above(0.5f, 1.0f, 0.001f, 1000.0f);
    above.SetPosition(glm::vec3(0.0f, 0.001f, 3.0f));
    above.LookAt(glm::vec3(0.0f));

    // Something that glows, seen through it. Light also bounces inside the glass.
    PathTracerSettings exact = settings;
    exact.exactGlass = true;
    exact.samples = 1024;
    const Object glow{ Square(5.0f, 0.0f, 1.0f), Matte(glm::vec3(0.0f), radiance) };
    const float through = 1.0f - 2.0f * 0.04f / 1.04f;
    CHECK(Near(Average(Render({ front, back, glow }, above, exact)), radiance * through, 0.01f));
    CHECK(Near(Average(Render({ sheet, glow }, above, exact)), radiance * through, 0.01f));

    // From air into glass, light gets closer together
    CHECK(Near(Average(Render({ front, glow }, above, exact)), radiance * 0.96f / 2.25f, 0.01f));

    // A lamp behind it, for a floor in front of the camera. Without bending, what comes through is 0.96 * 0.96.
    Camera below(0.5f, 1.0f, 0.001f, 1000.0f);
    below.SetPosition(glm::vec3(1.0f, 0.0f, 0.5f));
    below.LookAt(glm::vec3(0.0f));
    const Object floor{ Square(5.0f, 0.0f, 1.0f), Matte(albedo) };
    PointLight bulb(glm::vec3(0.0f, 0.0f, 2.0f), 4.0f, glm::vec3(1.0f), 5.0f);
    const PathTracerLighting lighting{ { bulb.ToGPUData() }, { bulb.ToGPUShape() }, nullptr };
    PathTracerSettings direct = settings;
    direct.maxBounces = 1;
    const glm::vec3 open = Average(Render({ floor }, below, direct, { glm::mat4(1.0f) }, lighting));
    CHECK(Near(Average(Render({ floor, front, back }, below, direct, { glm::mat4(1.0f) }, lighting)), open * 0.96f * 0.96f, 0.01f));
    CHECK(Near(Average(Render({ floor, sheet }, below, direct, { glm::mat4(1.0f) }, lighting)), open * through, 0.01f));
    direct.exactGlass = true;
    CHECK(Average(Render({ floor, front, back }, below, direct, { glm::mat4(1.0f) }, lighting)) == glm::vec3(0.0f));
}

// Both ways to find a lamp behind glass agree, and come close to the exact result for a thin pane
TEST(PathTracer_LampBehindGlass) {
    const Camera camera = LookingAlong(glm::vec3(2.0f, 0.5f, 0.8f), glm::vec3(0.0f));
    std::vector<Object> objects = { { Square(3.0f, 0.0f, 1.0f), Material(glm::vec3(0.7f, 0.5f, 0.3f), 0.5f, 0.0f) },
                                    { Square(0.5f, 1.5f, -1.0f), Matte(glm::vec3(0.0f), glm::vec3(4.0f, 3.0f, 2.0f)) },
                                    { Square(3.0f, 1.02f, 1.0f), Glass() }, { Square(3.0f, 1.0f, -1.0f), Glass() } };
    PathTracerSettings settings{ .width = 32, .height = 32, .samples = 512 };
    const glm::vec3 expected = Average(Render(objects, camera, settings));
    CHECK(expected.x > 0.02f);
    settings.strategy = PathTracerSettings::Strategy::OnlyLights;
    CHECK(Near(Average(Render(objects, camera, settings)), expected, 0.01f));
    settings.samples = 2048;
    settings.strategy = PathTracerSettings::Strategy::OnlySurfaces;
    CHECK(Near(Average(Render(objects, camera, settings)), expected, 0.02f));
    settings.strategy = PathTracerSettings::Strategy::Both;
    settings.exactGlass = true;
    CHECK(Near(Average(Render(objects, camera, settings)), expected, 0.05f));
}

// The same light from fewer pixels, also if their number does not divide the old one
TEST(SkyLightResized) {
    Random random;
    std::vector<glm::vec3> pixels;
    glm::vec3 sum(0.0f);
    for (int i = 0; i < 30 * 30; ++i) {
        pixels.push_back(random.Vec3(0.0f, 10.0f));
        sum += pixels.back() / 900.0f;
    }
    const SkyLight sky(30, pixels, glm::mat3(1.0f));
    for (uint32 size : { 30u, 15u, 13u, 1u }) {
        const SkyLight resized = sky.Resized(size);
        CHECK(resized.GetSize() == size);
        glm::vec3 average(0.0f);
        for (const SkyTexel& texel : resized.GetTexels()) average += texel.radiance / static_cast<float>(size * size);
        CHECK(glm::distance(average, sum) < 1e-3f);
    }
    const glm::vec3 corner = 0.25f * (pixels[0] + pixels[1] + pixels[30] + pixels[31]);
    CHECK(glm::distance(sky.Resized(15).GetTexels()[0].radiance, corner) < 1e-4f);
    CHECK(SkyLight(0, {}, glm::mat3(1.0f)).Resized(4).GetSize() == 0);
}
