// ============================================================================
// tests/GPUPathTracerTests.cpp
// The path tracer on every backend and ray tracing path, compared with the one on the CPU
// ============================================================================
#include "GPUTest.h"
#include "TestGeometry.h"
#include "TestScenes.h"

#include "metagfx/renderer/GPUPathTracer.h"
#include "metagfx/renderer/RayTracingMaterials.h"
#include "metagfx/renderer/SkyLight.h"
#include "metagfx/rhi/CommandBuffer.h"
#include "metagfx/rhi/Texture.h"
#include "metagfx/scene/Camera.h"
#include "metagfx/scene/Material.h"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <glm/gtc/matrix_transform.hpp>

using namespace metagfx;
using namespace metagfx::test;
using namespace metagfx::rhi;

namespace {

constexpr uint32 WIDTH = 60, HEIGHT = 45;  // Not multiples of a workgroup

struct Object {
    Geometry geometry;
    Material material;
};

Geometry Placed(Geometry geometry, const glm::mat4& transform) {
    const glm::mat3 normals = glm::transpose(glm::inverse(glm::mat3(transform)));
    for (Vertex& vertex : geometry.vertices) {
        vertex.position = glm::vec3(transform * glm::vec4(vertex.position, 1.0f));
        vertex.normal = glm::normalize(normals * vertex.normal);
    }
    return geometry;
}

Geometry Ball(const glm::vec3& center, float radius) {
    Geometry geometry = Sphere(16, 32);
    for (Vertex& vertex : geometry.vertices) vertex.normal = vertex.position;
    return Placed(geometry, glm::scale(glm::translate(glm::mat4(1.0f), center), glm::vec3(radius)));
}

// From -1 to 1 in x and z, facing up
Geometry Floor(const glm::mat4& transform) {
    Geometry geometry;
    for (const glm::vec2 corner : { glm::vec2(-1, -1), glm::vec2(-1, 1), glm::vec2(1, 1), glm::vec2(1, -1) }) {
        geometry.vertices.push_back(Vertex(glm::vec3(corner.x, 0, corner.y), glm::vec3(0, 1, 0), 1.5f * corner));
    }
    geometry.indices = { 0, 1, 2, 0, 2, 3 };
    return Placed(geometry, transform);
}

glm::mat4 At(const glm::vec3& position, const glm::vec3& scale = glm::vec3(1.0f), float degrees = 0.0f) {
    return glm::scale(glm::rotate(glm::translate(glm::mat4(1.0f), position), glm::radians(degrees), glm::vec3(1, 0, 0)), scale);
}

MaterialTexture MakeTexture(GraphicsDevice& device, Random& random, bool srgb) {
    auto image = CreateRef<Image>();
    image->width = 8;
    image->height = 6;
    image->srgb = srgb;
    for (uint32 i = 0; i < 4 * 8 * 6; ++i) image->pixels.push_back(static_cast<uint8>(random.Float(50.0f, 255.9f)));
    TextureDesc desc{};
    desc.width = desc.height = 1;
    desc.format = Format::R8G8B8A8_UNORM;
    desc.usage = TextureUsage::Sampled;
    return { device.CreateTexture(desc), image };
}

Material Glass(float roughness, bool thin) {
    Material material(glm::vec3(0.9f, 1.0f, 0.95f), roughness, 0.0f);
    material.SetTransmissive(true);
    material.SetGlass(1.5f, thin);
    return material;
}

// Every kind of material, without lights
std::vector<Object> MakeObjects(GraphicsDevice& device, Random& random) {
    std::vector<Object> objects;
    objects.push_back({ Floor(At({ 0, 0, 0 }, glm::vec3(4.0f))), Material(glm::vec3(0.5f), 0.6f, 0.0f) });
    objects.back().material.SetAlbedoMap(MakeTexture(device, random, true));
    objects.back().material.SetRoughnessMap(MakeTexture(device, random, false));
    objects.push_back({ Ball({ -1.3f, 0.5f, 0.0f }, 0.5f), Material(glm::vec3(0.9f, 0.6f, 0.3f), 0.3f, 1.0f) });
    objects.push_back({ Ball({ 0.0f, 0.5f, 0.3f }, 0.5f), Glass(0.0f, false) });
    objects.push_back({ Ball({ 1.2f, 0.4f, 0.6f }, 0.4f), Glass(0.4f, false) });
    objects.push_back({ Floor(At({ 1.0f, 1.0f, -0.6f }, glm::vec3(0.6f), 80.0f)), Glass(0.0f, true) });
    objects.push_back({ Floor(At({ 0.0f, 1.0f, -2.0f }, glm::vec3(1.5f), 90.0f)), Material(glm::vec3(0.9f), 0.1f, 1.0f) });
    objects.back().material.SetMirror(true);
    return objects;
}

Object Lamp(const glm::vec3& radiance, bool twoSided) {
    // Turned over, to shine down
    Object lamp{ Floor(At({ 0.3f, 2.5f, 0.5f }, glm::vec3(0.5f), 170.0f)), Material(glm::vec3(0.0f), 1.0f, 0.0f) };
    lamp.material.SetEmissiveFactor(radiance);
    lamp.material.SetAreaLight(true, twoSided);
    return lamp;
}

glm::vec3 Average(const std::vector<glm::vec3>& image) {
    glm::dvec3 sum(0.0);
    for (const glm::vec3& color : image) sum += color;
    return sum / static_cast<double>(image.size());
}

// Traces the same paths on both
void Compare(const Ref<GraphicsDevice>& device, const std::vector<Object>& objects, const PathTracerLighting& lighting,
             const std::vector<glm::mat4>& transforms, PathTracerSettings settings) {
    std::vector<SceneBVH::MeshView> meshes;
    std::vector<const Material*> materials;
    for (const Object& object : objects) {
        meshes.push_back({ object.geometry.vertices, object.geometry.indices, object.material.BlocksLight() });
        materials.push_back(&object.material);
    }
    SceneBVH bvh;
    bvh.Build(meshes, transforms);
    Camera camera(60.0f, static_cast<float>(WIDTH) / HEIGHT, 0.1f, 100.0f);
    camera.SetPosition(glm::vec3(0.5f, 1.6f, 3.5f));
    camera.LookAt(glm::vec3(0.0f, 0.6f, 0.0f));
    settings.width = WIDTH;
    settings.height = HEIGHT;

    const PathTracer reference(bvh, meshes, materials, transforms, lighting);
    settings.samples = 1;
    const std::vector<glm::vec3> expected = reference.Render(camera, settings);
    settings.samples = 16;
    const glm::vec3 expectedAverage = Average(reference.Render(camera, settings));
    CHECK(expectedAverage.x > 0.01f);

    const auto onGPU = RayTracingMaterials::Create(device, meshes, materials, transforms);
    CHECK(onGPU && onGPU->AddLights(meshes, materials));
    if (!onGPU) return;
    for (const auto& scene : MakeScenes(device, bvh, meshes, transforms)) {
        const auto tracer = GPUPathTracer::Create(device, *scene, *onGPU, lighting);
        CHECK(tracer != nullptr);
        if (!tracer) continue;
        settings.samples = 1;
        const std::vector<glm::vec3> image = tracer->Render(camera, settings);
        CHECK(image.size() == expected.size());
        size_t different = 0;
        for (size_t i = 0; i < image.size(); ++i) {
            const float tolerance = 0.02f * glm::length(expected[i]) + 1e-3f;
            if (!(glm::distance(image[i], expected[i]) < tolerance)) ++different;  // Also for NaN
        }
        // Small differences can lead a path to another triangle, or to another kind of reflection
        CHECK(different <= image.size() / 50);

        settings.samples = 16;
        const glm::vec3 average = Average(tracer->Render(camera, settings));
        const glm::vec3 error = glm::abs(average / expectedAverage - 1.0f);
        CHECK(std::max({ error.x, error.y, error.z }) < 0.01f);
        std::cout << (scene->GetPath() == RayTracingSupport::Hardware ? "hardware: " : "compute: ") << different << " of "
                  << image.size() << " paths differ, averages by " << 100.0f * std::max({ error.x, error.y, error.z }) << "%\n";
    }
}

} // namespace

GPU_TEST(PathTracer_Lamp) {
    Random random;
    std::vector<Object> objects = MakeObjects(*device, random);
    objects.push_back(Lamp(glm::vec3(20.0f, 15.0f, 10.0f), false));
    const std::vector<glm::mat4> once = { glm::mat4(1.0f) };
    Compare(device, objects, {}, once, {});
    Compare(device, objects, {}, once, { .exactGlass = true });

    objects.back() = Lamp(glm::vec3(20.0f), true);
    objects.back().material.SetEmissiveMap(MakeTexture(*device, random, true));
    // Not at the same height, where either floor could be hit
    Compare(device, objects, {}, { At({ -1, 0, 0 }, glm::vec3(0.5f)), At({ 1, 0.1f, 0.5f }, { -0.5f, 0.6f, 0.5f }) }, {});
}

GPU_TEST(PathTracer_SkyAndSmallLights) {
    Random random;
    const std::vector<Object> objects = MakeObjects(*device, random);
    std::vector<glm::vec3> pixels;
    for (int i = 0; i < 16 * 16; ++i) pixels.push_back(random.Vec3(0.0f, i == 100 ? 50.0f : 1.0f));
    const glm::mat3 rotation(glm::rotate(glm::mat4(1.0f), 0.7f, glm::normalize(glm::vec3(1, 2, 3))));
    PathTracerLighting lighting{ .sky = CreateRef<SkyLight>(16, pixels, rotation) };
    const std::vector<glm::mat4> once = { glm::mat4(1.0f) };
    Compare(device, objects, lighting, once, {});

    const auto add = [&](LightType type, const glm::vec3& position, const glm::vec3& direction, float intensity, float radius) {
        lighting.lights.push_back({ glm::vec4(position, static_cast<float>(type)), glm::vec4(glm::normalize(direction), 10.0f),
                                    glm::vec4(1.0f, 0.8f, 0.6f, intensity), glm::vec4(0.4f, 0.7f, 1.0f, 0.1f) });
        lighting.shapes.push_back({ glm::vec4(0, 0, 0, radius), glm::vec4(0.0f) });
    };
    add(LightType::Directional, {}, { -1, -2, -1 }, 2.0f, 0.05f);
    add(LightType::Area, {}, { 0, -1, 0 }, 100.0f, 0.0f);  // Stands for a mesh, so it must not count
    add(LightType::Point, { -1, 2, 1 }, { 0, -1, 0 }, 3.0f, 0.1f);
    add(LightType::Spot, { 1, 3, 1 }, { -0.3f, -1, -0.3f }, 8.0f, 0.0f);
    Compare(device, objects, lighting, once, {});
    lighting.sky = nullptr;
    Compare(device, objects, lighting, once, { .maxBounces = 1 });
}

// In parts, or with all rows at once
GPU_TEST(PathTracer_Rows) {
    Random random;
    std::vector<Object> objects = MakeObjects(*device, random);
    objects.push_back(Lamp(glm::vec3(20.0f), false));
    std::vector<SceneBVH::MeshView> meshes;
    std::vector<const Material*> materials;
    for (const Object& object : objects) {
        meshes.push_back({ object.geometry.vertices, object.geometry.indices, object.material.BlocksLight() });
        materials.push_back(&object.material);
    }
    const std::vector<glm::mat4> transforms = { glm::mat4(1.0f) };
    SceneBVH bvh;
    bvh.Build(meshes, transforms);
    const auto scene = ComputeRayTracingScene::Create(device, bvh);
    const auto onGPU = RayTracingMaterials::Create(device, meshes, materials, transforms);
    CHECK(scene && onGPU && onGPU->AddLights(meshes, materials));
    const auto tracer = GPUPathTracer::Create(device, *scene, *onGPU, {});
    CHECK(tracer != nullptr);
    if (!tracer) return;

    Camera camera(60.0f, 1.0f, 0.1f, 100.0f);
    camera.SetPosition(glm::vec3(0.5f, 1.6f, 3.5f));
    camera.LookAt(glm::vec3(0.0f, 0.6f, 0.0f));
    const PathTracerSettings settings{ .width = WIDTH, .height = HEIGHT, .samples = 3 };
    float finished = 0.0f;
    const std::vector<glm::vec3> expected = tracer->Render(camera, settings, [&](float part) {
        CHECK(part > finished);
        finished = part;
    });
    CHECK(finished == 1.0f);

    const auto image = tracer->CreateImage(WIDTH, HEIGHT);
    CHECK(image != nullptr);
    for (uint32 sample = 0; sample < settings.samples; ++sample) {
        for (const auto& [first, count] : { std::pair(0u, 24u), std::pair(24u, 100u) }) {
            auto cmd = device->CreateCommandBuffer();
            cmd->Begin();
            tracer->Trace(*cmd, sample % GPUPathTracer::FRAMES_IN_FLIGHT, *image, camera, settings, sample, first, count);
            cmd->End();
            device->SubmitAndWait(cmd);
        }
    }
    CHECK(tracer->Read(*image) == expected);
    CHECK(!tracer->CreateImage(0, 10));
}
