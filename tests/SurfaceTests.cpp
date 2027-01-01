// ============================================================================
// tests/SurfaceTests.cpp
// Materials and textures at ray hits on every backend of the build, compared with the CPU
// ============================================================================
#include "GPUTest.h"
#include "TestGeometry.h"

#include "metagfx/renderer/RayTracingMaterials.h"
#include "metagfx/renderer/RayTracingScene.h"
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
#include "surface_test.comp.spv.inl"
};
const std::vector<uint8> HARDWARE_SHADER = {
#include "surface_test_hardware.comp.spv.inl"
};

constexpr uint32 GRID = 64, SIDES = 2, INSTANCES = 2;  // As in the shader

struct Result {
    glm::vec3 albedo; float roughness;
    glm::vec3 emission; float metallic;
    glm::vec3 normal; float occlusion;
    glm::vec3 position; float hit;
};
static_assert(sizeof(Result) == 64);

// Only ray tracing uses the image. The flags need a texture too.
MaterialTexture MakeTexture(GraphicsDevice& device, Random& random, uint32 width, uint32 height, bool srgb) {
    auto image = CreateRef<Image>();
    image->width = width;
    image->height = height;
    image->srgb = srgb;
    for (uint32 i = 0; i < 4 * width * height; ++i) image->pixels.push_back(static_cast<uint8>(random.Float(0.0f, 255.9f)));
    TextureDesc desc{};
    desc.width = desc.height = 1;
    desc.format = Format::R8G8B8A8_UNORM;
    desc.usage = TextureUsage::Sampled;
    return { device.CreateTexture(desc), image };
}

glm::vec3 Texel(const Image& image, int x, int y) {
    const int width = static_cast<int>(image.width), height = static_cast<int>(image.height);
    const uint8* texel = &image.pixels[4 * (((y % height + height) % height) * width + (x % width + width) % width)];
    glm::vec3 color;
    for (int i = 0; i < 3; ++i) {
        const float value = texel[i] / 255.0f;
        color[i] = !image.srgb ? value : value <= 0.04045f ? value / 12.92f : std::pow((value + 0.055f) / 1.055f, 2.4f);
    }
    return color;
}

// Bilinear and repeated
glm::vec3 Sample(const MaterialTexture& texture, glm::vec2 texCoord) {
    const Image& image = *texture.image;
    const glm::vec2 position = texCoord * glm::vec2(image.width, image.height) - 0.5f;
    const glm::vec2 corner = glm::floor(position), weight = position - corner;
    const int x = static_cast<int>(corner.x), y = static_cast<int>(corner.y);
    return glm::mix(glm::mix(Texel(image, x, y), Texel(image, x + 1, y), weight.x),
                    glm::mix(Texel(image, x, y + 1), Texel(image, x + 1, y + 1), weight.x), weight.y);
}

// The unit square, facing +z
Geometry Square(const glm::mat2& uvMatrix, const glm::vec2& uvOffset) {
    Geometry geometry;
    for (const glm::vec2& corner : { glm::vec2(0, 0), glm::vec2(1, 0), glm::vec2(1, 1), glm::vec2(0, 1) }) {
        geometry.vertices.push_back(Vertex(glm::vec3(corner, 0.0f), glm::vec3(0, 0, 1), uvMatrix * corner + uvOffset));
    }
    geometry.indices = { 0, 1, 2, 0, 2, 3 };
    return geometry;
}

std::vector<Result> Trace(const Ref<GraphicsDevice>& device, const RayTracingScene& scene, const RayTracingMaterials& materials) {
    const uint32 layers = SIDES * INSTANCES;
    std::vector<Result> results(GRID * GRID * layers);
    const uint64 size = results.size() * sizeof(Result);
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
    setDesc.bindings.push_back({ 11, DescriptorType::ReadWriteStorageBuffer, ShaderStage::Compute, output, nullptr, nullptr });
    auto set = device->CreateDescriptorSet(setDesc);
    set->Update();

    ShaderDesc shaderDesc{};
    shaderDesc.stage = ShaderStage::Compute;
    shaderDesc.code = scene.GetPath() == RayTracingSupport::Hardware ? HARDWARE_SHADER : SHADER;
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
    cmd->Dispatch(GRID / 8, GRID / 8, layers);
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
    const glm::vec3 difference = glm::abs(a - b);
    return std::max({ difference.x, difference.y, difference.z }) < tolerance;  // False for NaN
}

// The normal that model.frag computes. Moving one pixel to the right and down, as seen from the camera,
// changes the texture coordinates by right and down.
glm::vec3 MappedNormal(const glm::vec3& mapped, const glm::vec3& normal, const glm::vec3& worldRight,
                       const glm::vec3& worldDown, const glm::vec2& right, const glm::vec2& down) {
    const glm::vec3 tangent = glm::normalize(worldRight * down.y - worldDown * right.y);
    const glm::vec3 bitangent = -glm::normalize(glm::cross(normal, tangent));
    return glm::normalize(glm::mat3(tangent, bitangent, normal) * (mapped * 2.0f - 1.0f));
}

void CheckMaterial(const Ref<GraphicsDevice>& device, const Material& material, const glm::mat2& uvMatrix, const glm::vec2& uvOffset) {
    Geometry square = Square(uvMatrix, uvOffset);
    // A mesh before it, so that the offsets matter. Rays do not get there.
    const Geometry other = Square(glm::mat2(1.0f), glm::vec2(0.0f));
    Geometry moved = other;
    for (Vertex& vertex : moved.vertices) vertex.position.z += 50.0f;
    const std::vector<SceneBVH::MeshView> meshes = { { moved.vertices, moved.indices }, { square.vertices, square.indices } };
    // The second one is mirrored, and still covers x = 10 to 11
    const std::vector<glm::mat4> transforms = {
        glm::mat4(1.0f), glm::scale(glm::translate(glm::mat4(1.0f), glm::vec3(11, 0, 0)), glm::vec3(-1, 1, 1))
    };
    SceneBVH bvh;
    bvh.Build(meshes, transforms);

    std::vector<std::unique_ptr<RayTracingScene>> scenes;
    scenes.push_back(ComputeRayTracingScene::Create(device, bvh));
    if (device->GetDeviceInfo().rayTracing == RayTracingSupport::Hardware) {
        std::vector<HardwareRayTracingScene::MeshBuffers> buffers;
        for (const Geometry* geometry : { &moved, &square }) {
            BufferDesc desc{};
            desc.usage = BufferUsage::AccelerationStructureInput;
            desc.memoryUsage = MemoryUsage::CPUToGPU;
            desc.size = geometry->vertices.size() * sizeof(Vertex);
            auto vertices = device->CreateBuffer(desc);
            vertices->CopyData(geometry->vertices.data(), desc.size);
            desc.size = geometry->indices.size() * sizeof(uint32);
            auto indices = device->CreateBuffer(desc);
            indices->CopyData(geometry->indices.data(), desc.size);
            buffers.push_back({ vertices, 4, indices, 6 });
        }
        scenes.push_back(HardwareRayTracingScene::Create(device, buffers, transforms));
    }
    auto materials = RayTracingMaterials::Create(device, meshes, { nullptr, &material }, transforms);
    CHECK(materials != nullptr && materials->GetMemory() > 0);
    if (!materials) return;

    for (const auto& scene : scenes) {
        CHECK(scene != nullptr);
        if (!scene) continue;
        const std::vector<Result> results = Trace(device, *scene, *materials);
        uint32 misses = 0, colors = 0, values = 0, normals = 0, positions = 0;
        for (uint32 i = 0; i < results.size(); ++i) {
            const Result& result = results[i];
            const glm::uvec2 cell(i % GRID, i / GRID % GRID);
            const uint32 layer = i / GRID / GRID;
            const float front = layer % 2 == 0 ? 1.0f : -1.0f, mirror = layer / 2 == 0 ? 1.0f : -1.0f;
            const glm::vec2 place = (glm::vec2(cell) + 0.5f) / float(GRID);
            const glm::vec2 local(mirror > 0.0f ? place.x : 1.0f - place.x, place.y);
            const glm::vec2 texCoord = uvMatrix * local + uvOffset;
            misses += result.hit != 1.0f;
            positions += !Near(result.position, glm::vec3(place.x + 10.0f * (layer / 2), place.y, 0.0f), 1e-4f);

            const auto sample = [&](MaterialTextureFlags flag) { return Sample(material.GetMap(flag), texCoord); };
            // The GPU filters with steps of 1/256
            colors += !Near(result.albedo, material.HasAlbedoMap() ? sample(MaterialTextureFlags::HasAlbedoMap)
                                                                   : material.GetAlbedo(), 0.01f);
            glm::vec3 emission = material.GetEmissiveFactor();
            if (material.HasEmissiveMap()) emission *= sample(MaterialTextureFlags::HasEmissiveMap);
            colors += !Near(result.emission, emission, 0.03f);

            glm::vec3 expected(1.0f, material.GetRoughness(), material.GetMetallic());
            if (material.HasAOMap()) expected.r = sample(MaterialTextureFlags::HasAOMap).r;
            if (material.HasRoughnessMap()) expected.g = sample(MaterialTextureFlags::HasRoughnessMap).r;
            if (material.HasMetallicMap()) expected.b = sample(MaterialTextureFlags::HasMetallicMap).r;
            if (material.HasMetallicRoughnessMap()) expected = sample(MaterialTextureFlags::HasMetallicRoughnessMap);
            expected.g = std::max(expected.g, 0.04f);
            values += !Near({ result.occlusion, result.roughness, result.metallic }, expected, 0.01f);

            glm::vec3 normal(0.0f, 0.0f, front);
            if (material.HasNormalMap()) {
                const glm::vec3 right(front, 0, 0), down(0, -1, 0);  // On the screen, from this side
                normal = MappedNormal(sample(MaterialTextureFlags::HasNormalMap), normal, right, down,
                                      uvMatrix * glm::vec2(front * mirror, 0.0f), uvMatrix * glm::vec2(0.0f, -1.0f));
            }
            normals += !Near(result.normal, normal, 0.05f);
        }
        CHECK(misses == 0);
        CHECK(positions == 0);
        CHECK(colors == 0);
        CHECK(values == 0);
        CHECK(normals <= results.size() / 200);  // Nearly opposite directions in random maps cancel each other out
        if (misses + positions + colors + values + normals > 0) {
            std::cout << misses << " misses, " << positions << " positions, " << colors << " colors, " << values
                      << " values, " << normals << " normals differ\n";
        }
    }
}

} // namespace

GPU_TEST(Surface) {
    Random random;
    const glm::mat2 repeated(3.0f, 0.0f, 0.0f, 2.0f), mirrored(-1.5f, 0.0f, 0.0f, 1.0f), rotated(0.5f, 1.2f, -1.2f, 0.5f);

    Material plain(glm::vec3(0.2f, 0.5f, 0.8f), 0.3f, 0.7f);
    plain.SetEmissiveFactor(glm::vec3(1.0f, 2.0f, 0.5f));
    CheckMaterial(device, plain, glm::mat2(1.0f), glm::vec2(0.0f));

    // Different sizes, and one image used twice
    Material separate = plain;
    separate.SetAlbedoMap(MakeTexture(*device, random, 16, 7, true));
    separate.SetEmissiveMap(MakeTexture(*device, random, 5, 9, true));
    separate.SetNormalMap(MakeTexture(*device, random, 8, 8, false));
    separate.SetRoughnessMap(MakeTexture(*device, random, 3, 12, false));
    separate.SetMetallicMap(separate.GetMap(MaterialTextureFlags::HasRoughnessMap));
    separate.SetAOMap(MakeTexture(*device, random, 1, 1, false));
    CheckMaterial(device, separate, repeated, glm::vec2(-0.4f, 7.3f));
    CheckMaterial(device, separate, mirrored, glm::vec2(0.0f));

    // Any map can be in either color space
    Material combined = plain;
    combined.SetMetallicRoughnessMap(MakeTexture(*device, random, 11, 6, false));
    combined.SetNormalMap(MakeTexture(*device, random, 6, 6, true));
    CheckMaterial(device, combined, rotated, glm::vec2(0.25f, 0.5f));
}
