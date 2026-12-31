// ============================================================================
// tests/ComputeTests.cpp
// Compute shaders on every backend of the build
// ============================================================================
#include "Test.h"

#include "metagfx/rhi/Buffer.h"
#include "metagfx/rhi/CommandBuffer.h"
#include "metagfx/rhi/DescriptorSet.h"
#include "metagfx/rhi/GraphicsDevice.h"
#include "metagfx/rhi/Pipeline.h"
#include "metagfx/rhi/Shader.h"

#include <SDL3/SDL.h>

#include <cstring>

using namespace metagfx;
using namespace metagfx::rhi;

namespace {

const std::vector<uint8> SHADER = {
#include "compute_test.comp.spv.inl"
};

constexpr uint32 WORKGROUP_WIDTH = 8, WORKGROUP_HEIGHT = 4;  // Set in the shader
constexpr uint32 GROUPS_X = 5, GROUPS_Y = 3;
constexpr uint32 WIDTH = GROUPS_X * WORKGROUP_WIDTH, HEIGHT = GROUPS_Y * WORKGROUP_HEIGHT;
constexpr uint32 COUNT = WIDTH * HEIGHT;
constexpr uint64 SIZE = COUNT * sizeof(uint32);

struct Params {
    uint32 factor, offset, width, padding = 0;
};

Ref<Buffer> MakeBuffer(GraphicsDevice& device, uint64 size, BufferUsage usage, MemoryUsage memory) {
    BufferDesc desc{};
    desc.size = size;
    desc.usage = usage;
    desc.memoryUsage = memory;
    return device.CreateBuffer(desc);
}

Ref<DescriptorSet> MakeSet(GraphicsDevice& device, Ref<Buffer> input, Ref<Buffer> output, const Params& params) {
    auto settings = MakeBuffer(device, sizeof(params), BufferUsage::Uniform, MemoryUsage::CPUToGPU);
    settings->CopyData(&params, sizeof(params));

    DescriptorSetDesc desc;
    desc.bindings = {
        { 0, DescriptorType::StorageBuffer, ShaderStage::Compute, input, nullptr, nullptr },
        { 1, DescriptorType::ReadWriteStorageBuffer, ShaderStage::Compute, output, nullptr, nullptr },
        { 2, DescriptorType::UniformBuffer, ShaderStage::Compute, settings, nullptr, nullptr },
    };
    auto set = device.CreateDescriptorSet(desc);
    set->Update();
    return set;
}

// Runs input -> middle -> output in one command buffer and copies the output back. The second
// step leaves out the last row of workgroups.
void CheckCompute(GraphicsDevice& device) {
    std::vector<uint32> values(COUNT);
    for (uint32 i = 0; i < COUNT; ++i) values[i] = i * i + 1;
    const std::vector<uint32> untouched(COUNT, 0xDEADBEEF);

    auto input = MakeBuffer(device, SIZE, BufferUsage::Storage, MemoryUsage::CPUToGPU);
    input->CopyData(values.data(), SIZE);
    auto middle = MakeBuffer(device, SIZE, BufferUsage::Storage, MemoryUsage::GPUOnly);
    auto output = MakeBuffer(device, SIZE, BufferUsage::Storage | BufferUsage::TransferSrc, MemoryUsage::CPUToGPU);
    output->CopyData(untouched.data(), SIZE);
    auto readback = MakeBuffer(device, SIZE, BufferUsage::TransferDst, MemoryUsage::GPUToCPU);

    auto first = MakeSet(device, input, middle, { 3, 7, WIDTH });
    auto second = MakeSet(device, middle, output, { 5, 11, WIDTH });

    ShaderDesc shaderDesc{};
    shaderDesc.stage = ShaderStage::Compute;
    shaderDesc.code = SHADER;
    ComputePipelineDesc pipelineDesc;
    pipelineDesc.shader = device.CreateShader(shaderDesc);
    pipelineDesc.descriptorSetLayout = first;
    auto pipeline = device.CreateComputePipeline(pipelineDesc);
    CHECK(pipeline && pipeline->IsCompute());

    auto cmd = device.CreateCommandBuffer();
    cmd->Begin();
    cmd->BindPipeline(pipeline);
    cmd->BindDescriptorSet(pipeline, first);
    cmd->Dispatch(GROUPS_X, GROUPS_Y);
    cmd->BufferMemoryBarrier(middle, BufferAccess::ComputeWrite, BufferAccess::ComputeRead);
    cmd->BindDescriptorSet(pipeline, second);
    cmd->Dispatch(GROUPS_X, GROUPS_Y - 1);
    cmd->BufferMemoryBarrier(output, BufferAccess::ComputeWrite, BufferAccess::CopyRead);
    cmd->CopyBuffer(output, readback, SIZE);
    cmd->BufferMemoryBarrier(readback, BufferAccess::CopyWrite, BufferAccess::HostRead);
    cmd->End();
    device.SubmitAndWait(cmd);

    const void* data = readback->Map();
    CHECK(data != nullptr);
    if (!data) return;
    std::vector<uint32> results(COUNT);
    std::memcpy(results.data(), data, SIZE);
    readback->Unmap();

    const uint32 written = WIDTH * (GROUPS_Y - 1) * WORKGROUP_HEIGHT;
    for (uint32 i = 0; i < COUNT; ++i) {
        CHECK(results[i] == (i < written ? (values[i] * 3 + 7) * 5 + 11 : untouched[i]));
    }
}

// Twice, since the application can return to a backend it has left
void CheckBackend(GraphicsAPI api, SDL_WindowFlags flags) {
    CHECK(SDL_Init(SDL_INIT_VIDEO));
    for (int i = 0; i < 2; ++i) {
        SDL_Window* window = SDL_CreateWindow("Compute test", 64, 64, flags | SDL_WINDOW_HIDDEN);
        CHECK(window != nullptr);
        if (!window) return;
        if (auto device = CreateGraphicsDevice(api, window)) {
            CheckCompute(*device);
            CheckCompute(*device);
            device->WaitIdle();
        } else {
            CHECK(!"No device");
        }
        SDL_DestroyWindow(window);
    }
}

} // namespace

#ifdef METAGFX_USE_VULKAN
TEST(Compute_Vulkan) { CheckBackend(GraphicsAPI::Vulkan, SDL_WINDOW_VULKAN); }
#endif
#ifdef METAGFX_USE_METAL
TEST(Compute_Metal) { CheckBackend(GraphicsAPI::Metal, SDL_WINDOW_METAL); }
#endif
#ifdef METAGFX_USE_WEBGPU
TEST(Compute_WebGPU) { CheckBackend(GraphicsAPI::WebGPU, 0); }
#endif
