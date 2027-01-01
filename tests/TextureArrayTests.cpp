// ============================================================================
// tests/TextureArrayTests.cpp
// Textures with several layers, read by a compute shader on every backend of the build
// ============================================================================
#include "GPUTest.h"

#include "metagfx/rhi/Buffer.h"
#include "metagfx/rhi/CommandBuffer.h"
#include "metagfx/rhi/DescriptorSet.h"
#include "metagfx/rhi/Pipeline.h"
#include "metagfx/rhi/Sampler.h"
#include "metagfx/rhi/Shader.h"
#include "metagfx/rhi/Texture.h"

#include <cmath>
#include <cstring>
#include <glm/glm.hpp>

using namespace metagfx;
using namespace metagfx::rhi;

namespace {

const std::vector<uint8> SHADER = {
#include "texture_array_test.comp.spv.inl"
};

// Not a multiple of 64 wide, since WebGPU needs padded rows
constexpr uint32 WIDTH = 37, HEIGHT = 5;

// Different in every texel and layer
uint8 Texel(uint32 x, uint32 y, uint32 layer, uint32 channel) {
    return static_cast<uint8>((x * 7 + y * 31 + layer * 83 + channel * 53) % 256);
}

float ToLinear(float value) {
    return value <= 0.04045f ? value / 12.92f : std::pow((value + 0.055f) / 1.055f, 2.4f);
}

void CheckLayers(GraphicsDevice& device, uint32 layers, Format format) {
    std::vector<uint8> pixels;
    for (uint32 layer = 0; layer < layers; ++layer) {
        for (uint32 y = 0; y < HEIGHT; ++y) {
            for (uint32 x = 0; x < WIDTH; ++x) {
                for (uint32 channel = 0; channel < 4; ++channel) pixels.push_back(Texel(x, y, layer, channel));
            }
        }
    }

    TextureDesc textureDesc{};
    textureDesc.type = TextureType::Texture2DArray;
    textureDesc.width = WIDTH;
    textureDesc.height = HEIGHT;
    textureDesc.arrayLayers = layers;
    textureDesc.format = format;
    textureDesc.usage = TextureUsage::Sampled;
    auto texture = device.CreateTexture(textureDesc);
    texture->UploadData(pixels.data(), pixels.size());
    auto sampler = device.CreateSampler(SamplerDesc{});

    const uint64 count = 2ull * WIDTH * HEIGHT * layers, size = count * sizeof(glm::vec4);
    BufferDesc bufferDesc{};
    bufferDesc.size = size;
    bufferDesc.usage = BufferUsage::Storage | BufferUsage::TransferSrc;
    bufferDesc.memoryUsage = MemoryUsage::GPUOnly;
    auto output = device.CreateBuffer(bufferDesc);
    bufferDesc.usage = BufferUsage::TransferDst;
    bufferDesc.memoryUsage = MemoryUsage::GPUToCPU;
    auto readback = device.CreateBuffer(bufferDesc);

    DescriptorSetDesc setDesc;
    setDesc.bindings = {
        { 0, DescriptorType::SampledTexture, ShaderStage::Compute, nullptr, texture, sampler },
        { 2, DescriptorType::ReadWriteStorageBuffer, ShaderStage::Compute, output, nullptr, nullptr },
    };
    auto set = device.CreateDescriptorSet(setDesc);
    set->Update();

    ShaderDesc shaderDesc{};
    shaderDesc.stage = ShaderStage::Compute;
    shaderDesc.code = SHADER;
    ComputePipelineDesc pipelineDesc;
    pipelineDesc.shader = device.CreateShader(shaderDesc);
    pipelineDesc.descriptorSetLayout = set;
    auto pipeline = device.CreateComputePipeline(pipelineDesc);
    CHECK(pipeline != nullptr);
    if (!pipeline) return;

    auto cmd = device.CreateCommandBuffer();
    cmd->Begin();
    cmd->BindPipeline(pipeline);
    cmd->BindDescriptorSet(pipeline, set);
    cmd->Dispatch(WIDTH, HEIGHT, layers);
    cmd->BufferMemoryBarrier(output, BufferAccess::ComputeWrite, BufferAccess::CopyRead);
    cmd->CopyBuffer(output, readback, size);
    cmd->BufferMemoryBarrier(readback, BufferAccess::CopyWrite, BufferAccess::HostRead);
    cmd->End();
    device.SubmitAndWait(cmd);

    const void* data = readback->Map();
    CHECK(data != nullptr);
    if (!data) return;
    std::vector<glm::vec4> results(count);
    std::memcpy(results.data(), data, size);
    readback->Unmap();

    const bool srgb = format == Format::R8G8B8A8_SRGB;
    const auto expected = [&](uint32 x, uint32 y, uint32 layer, uint32 channel) {
        const float value = Texel(x % WIDTH, y, layer, channel) / 255.0f;
        return srgb && channel < 3 ? ToLinear(value) : value;  // Before filtering
    };
    uint32 wrong = 0;
    for (uint32 i = 0; i < count; i += 2) {
        const uint32 x = i / 2 % WIDTH, y = i / 2 / WIDTH % HEIGHT, layer = i / 2 / WIDTH / HEIGHT;
        for (uint32 channel = 0; channel < 4; ++channel) {
            const float here = expected(x, y, layer, channel), next = expected(x + 1, y, layer, channel);
            wrong += !(std::abs(results[i][channel] - here) < 0.01f);
            wrong += !(std::abs(results[i + 1][channel] - 0.5f * (here + next)) < 0.01f);
        }
    }
    CHECK(wrong == 0);
}

} // namespace

GPU_TEST(TextureArray) {
    CheckLayers(*device, 3, Format::R8G8B8A8_UNORM);
    CheckLayers(*device, 3, Format::R8G8B8A8_SRGB);
    CheckLayers(*device, 6, Format::R8G8B8A8_UNORM);  // As many as a cubemap
    CheckLayers(*device, 1, Format::R8G8B8A8_UNORM);
}
