// ============================================================================
// tests/PathSceneTests.cpp
// Glowing triangles and the sky, as the shaders of the path tracer see them
// ============================================================================
#include "GPUTest.h"
#include "TestGeometry.h"

#include "../src/renderer/SkyBuffer.h"
#include "metagfx/renderer/GlowingTriangles.h"
#include "metagfx/renderer/HitSurface.h"
#include "metagfx/renderer/RayTracingMaterials.h"
#include "metagfx/renderer/RayTracingScene.h"
#include "metagfx/renderer/SkyLight.h"
#include "metagfx/rhi/Buffer.h"
#include "metagfx/rhi/CommandBuffer.h"
#include "metagfx/rhi/DescriptorSet.h"
#include "metagfx/rhi/Pipeline.h"
#include "metagfx/rhi/Shader.h"
#include "metagfx/rhi/Texture.h"
#include "metagfx/scene/Material.h"

#include <cmath>
#include <cstring>
#include <glm/gtc/matrix_transform.hpp>

using namespace metagfx;
using namespace metagfx::test;
using namespace metagfx::rhi;

namespace {

const std::vector<uint8> SHADER = {
#include "path_scene_test.comp.spv.inl"
};

constexpr uint32 COUNT = 256, GROUP_SIZE = 64;  // The second one as in the shader

struct Result {
    glm::vec3 corner; float cumulative;
    glm::vec3 edgeU; float density;
    glm::vec3 edgeV; float twoSided;
    glm::vec3 normal; float count;
    glm::vec4 average, radiance;
    glm::vec3 skyRadiance; float skyDensity;
    glm::vec4 skyThreshold;
    uint32 skyOther, skySize, padding[2];
    glm::vec4 toSky, fromSky;
};
static_assert(sizeof(Result) == 176);

std::vector<Result> Read(const Ref<GraphicsDevice>& device, const RayTracingScene& scene, const RayTracingMaterials& materials,
                         const Ref<Buffer>& sky) {
    std::vector<Result> results(COUNT);
    const uint64 size = COUNT * sizeof(Result);
    BufferDesc bufferDesc{};
    bufferDesc.size = size;
    bufferDesc.usage = BufferUsage::Storage | BufferUsage::TransferSrc;
    auto output = device->CreateBuffer(bufferDesc);
    bufferDesc.usage = BufferUsage::TransferDst;
    bufferDesc.memoryUsage = MemoryUsage::GPUToCPU;
    auto readback = device->CreateBuffer(bufferDesc);

    DescriptorSetDesc setDesc;
    setDesc.bindings = scene.GetBindings(ShaderStage::Compute, 0);
    for (const DescriptorBindingDesc& binding : materials.GetBindings(ShaderStage::Compute, 4)) setDesc.bindings.push_back(binding);
    setDesc.bindings.push_back({ 10, DescriptorType::StorageBuffer, ShaderStage::Compute, sky, nullptr, nullptr });
    setDesc.bindings.push_back({ 11, DescriptorType::ReadWriteStorageBuffer, ShaderStage::Compute, output, nullptr, nullptr });
    auto set = device->CreateDescriptorSet(setDesc);
    set->Update();

    ShaderDesc shaderDesc{};
    shaderDesc.stage = ShaderStage::Compute;
    shaderDesc.code = SHADER;
    ComputePipelineDesc pipelineDesc;
    pipelineDesc.shader = device->CreateShader(shaderDesc);
    pipelineDesc.descriptorSetLayout = set;
    auto pipeline = device->CreateComputePipeline(pipelineDesc);
    CHECK(pipeline != nullptr);
    if (!pipeline) return results;

    auto cmd = device->CreateCommandBuffer();
    cmd->Begin();
    cmd->BindPipeline(pipeline);
    cmd->BindDescriptorSet(pipeline, set);
    cmd->Dispatch(COUNT / GROUP_SIZE);
    cmd->BufferMemoryBarrier(output, BufferAccess::ComputeWrite, BufferAccess::CopyRead);
    cmd->CopyBuffer(output, readback, size);
    cmd->BufferMemoryBarrier(readback, BufferAccess::CopyWrite, BufferAccess::HostRead);
    cmd->End();
    device->SubmitAndWait(cmd);
    const void* data = readback->Map();
    CHECK(data != nullptr);
    if (data) std::memcpy(results.data(), data, size);
    readback->Unmap();
    return results;
}

bool Near(const glm::vec3& a, const glm::vec3& b, float tolerance) {
    return glm::all(glm::lessThan(glm::abs(a - b), glm::vec3(tolerance)));  // False for NaN
}

} // namespace

GPU_TEST(PathScene) {
    Random random;
    // Two lamps, one with a texture, and something that does not glow between them
    Geometry geometry[3];
    for (Geometry& mesh : geometry) {
        mesh = TriangleSoup(random, 20, 0.5f);
        for (Vertex& vertex : mesh.vertices) {
            vertex.normal = random.Vec3(-1.0f, 1.0f);
            vertex.texCoord = glm::vec2(random.Vec3(-2.0f, 2.0f));
        }
    }
    auto image = CreateRef<Image>();
    image->width = 9;
    image->height = 5;
    image->srgb = true;
    for (uint32 i = 0; i < 4 * 9 * 5; ++i) image->pixels.push_back(static_cast<uint8>(random.Float(0.0f, 255.9f)));
    TextureDesc textureDesc{};
    textureDesc.width = textureDesc.height = 1;
    textureDesc.format = Format::R8G8B8A8_UNORM;
    textureDesc.usage = TextureUsage::Sampled;

    Material lamp, dark, screen;
    lamp.SetEmissiveFactor(glm::vec3(3.0f, 2.0f, 1.0f));
    lamp.SetAreaLight(true, false);
    screen.SetEmissiveFactor(glm::vec3(2.0f));
    screen.SetEmissiveMap({ device->CreateTexture(textureDesc), image });
    std::vector<SceneBVH::MeshView> meshes;
    for (const Geometry& mesh : geometry) meshes.push_back({ mesh.vertices, mesh.indices });
    const std::vector<const Material*> materials = { &lamp, &dark, &screen };
    std::vector<glm::mat4> transforms = { glm::mat4(1.0f) };
    SceneBVH bvh;
    bvh.Build(meshes, transforms);

    std::vector<glm::vec3> pixels;
    for (int i = 0; i < 15 * 15; ++i) pixels.push_back(random.Vec3(0.0f, 10.0f));
    const glm::mat3 rotation(glm::rotate(glm::mat4(1.0f), 0.7f, glm::normalize(glm::vec3(1, 2, 3))));
    const SkyLight sky(15, pixels, rotation);

    const auto scene = ComputeRayTracingScene::Create(device, bvh);
    const auto onGPU = RayTracingMaterials::Create(device, meshes, materials, transforms);
    CHECK(scene && onGPU);
    if (!scene || !onGPU) return;
    const auto noSky = CreateSkyBuffer(*device, nullptr), withSky = CreateSkyBuffer(*device, &sky);

    const Result nothing = Read(device, *scene, *onGPU, noSky)[0];
    CHECK(nothing.count == 0.0f && nothing.skySize == 0);

    CHECK(onGPU->AddLights(meshes, materials));
    GlowingTriangles expected(meshes, materials);
    for (int step = 0; step < 2; ++step) {
        if (step == 1) {  // Moved, and a mirrored copy
            transforms = { glm::translate(glm::mat4(1.0f), glm::vec3(1, 2, 3)), glm::scale(glm::mat4(1.0f), glm::vec3(-1, 2, 1)) };
            CHECK(onGPU->SetTransforms(transforms));
        }
        expected.SetTransforms(transforms);
        const auto& lights = expected.GetLights();
        CHECK(lights.size() == 40 * transforms.size());
        CHECK(lights.back().cumulative == 1.0f);

        const std::vector<Result> results = Read(device, *scene, *onGPU, withSky);
        uint32 wrongLights = 0, wrongColors = 0, wrongSky = 0;
        for (size_t i = 0; i < lights.size(); ++i) {
            const GlowingTriangles::Light& light = lights[i];
            const Result& result = results[i];
            wrongLights += result.corner != light.corner || result.edgeU != light.edgeU || result.edgeV != light.edgeV ||
                           result.normal != light.normal || glm::vec3(result.average) != light.radiance ||
                           result.cumulative != light.cumulative || result.density != light.density ||
                           result.twoSided != (light.twoSided ? 1.0f : 0.0f) || result.count != static_cast<float>(lights.size());
            glm::vec3 radiance = light.radiance;
            if (light.mesh == 2) {
                const Vertex* corners = &geometry[2].vertices[3 * light.triangle];
                radiance = 2.0f * SampleImage(*image, 0.5f * corners[0].texCoord + 0.2f * corners[1].texCoord + 0.3f * corners[2].texCoord);
            }
            wrongColors += !Near(result.radiance, radiance, 0.03f);  // The GPU filters with steps of 1/256
        }
        for (size_t i = 0; i < pixels.size(); ++i) {
            const SkyTexel& texel = sky.GetTexels()[i];
            const Result& result = results[i];
            wrongSky += result.skyRadiance != texel.radiance || result.skyDensity != texel.density ||
                        result.skyThreshold.x != texel.threshold || result.skyOther != texel.other || result.skySize != 15 ||
                        !Near(result.toSky, sky.GetWorldToLight() * glm::vec3(1, 2, 3), 1e-5f) ||
                        !Near(result.fromSky, sky.GetLightToWorld() * glm::vec3(1, 2, 3), 1e-5f);
        }
        CHECK(wrongLights == 0);
        CHECK(wrongColors == 0);
        CHECK(wrongSky == 0);
    }
}
