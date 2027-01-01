// ============================================================================
// src/renderer/RayTracingCheck.cpp
// ============================================================================
#include "metagfx/renderer/RayTracingCheck.h"

#include "metagfx/core/Logger.h"
#include "metagfx/renderer/RayTracingScene.h"
#include "metagfx/rhi/Buffer.h"
#include "metagfx/rhi/CommandBuffer.h"
#include "metagfx/rhi/DescriptorSet.h"
#include "metagfx/rhi/GraphicsDevice.h"
#include "metagfx/rhi/Pipeline.h"
#include "metagfx/rhi/Shader.h"
#include "metagfx/scene/SceneBVH.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <thread>

namespace metagfx {

using namespace rhi;

namespace {

const std::vector<uint8> TRACE_RAYS_SHADER = {
#include "trace_rays.comp.spv.inl"
};
const std::vector<uint8> TRACE_RAYS_HARDWARE_SHADER = {
#include "trace_rays_hardware.comp.spv.inl"
};

constexpr uint32 WORKGROUP_SIZE = 64;     // Set in the shader
constexpr uint32 BATCH_SIZE = 1u << 20;   // Keeps the buffers at 32 MB
constexpr float MAX_DISTANCE = 1e30f;     // The shader needs a finite one
constexpr float SAME_DISTANCE = 1e-5f;    // Between two triangles, relative
constexpr float MAX_ERROR = 1e-4f;        // On the same triangle, relative to the coordinates
constexpr int REPETITIONS = 3;            // The fastest one counts

// These match trace_rays.comp
struct GPURay {
    glm::vec3 origin;
    float tMin;
    glm::vec3 direction;
    float tMax;
};
static_assert(sizeof(GPURay) == 32);

struct GPUResult {
    float t;
    uint32 mesh, triangle, instance;
    glm::vec2 barycentrics;
    uint32 frontFace;
    uint32 stamp;
};
static_assert(sizeof(GPUResult) == 32);

struct Settings {
    uint32 rayCount;
    uint32 type;
    uint32 stamp;
    uint32 padding = 0;
};

enum QueryType : uint32 { CLOSEST, ANY, SHADOW };  // As in trace_rays.comp

using Clock = std::chrono::steady_clock;

float MillisecondsSince(Clock::time_point start) {
    return std::chrono::duration<float, std::milli>(Clock::now() - start).count();
}

// Traces batches of rays with trace_rays.comp
class BatchTracer {
public:
    BatchTracer(const Ref<GraphicsDevice>& device, const RayTracingScene& scene, uint32 capacity)
        : m_Device(device) {
        const uint64 raySize = capacity * sizeof(GPURay), resultSize = capacity * sizeof(GPUResult);
        m_Rays = MakeBuffer(raySize, BufferUsage::Storage, MemoryUsage::CPUToGPU);
        m_Results = MakeBuffer(resultSize, BufferUsage::Storage | BufferUsage::TransferSrc, MemoryUsage::GPUOnly);
        m_Readback = MakeBuffer(resultSize, BufferUsage::TransferDst, MemoryUsage::GPUToCPU);
        m_Settings = MakeBuffer(sizeof(Settings), BufferUsage::Uniform, MemoryUsage::CPUToGPU);

        DescriptorSetDesc setDesc;
        setDesc.bindings = scene.GetBindings(ShaderStage::Compute, 0);
        setDesc.bindings.push_back({ 4, DescriptorType::StorageBuffer, ShaderStage::Compute, m_Rays, nullptr, nullptr });
        setDesc.bindings.push_back({ 5, DescriptorType::ReadWriteStorageBuffer, ShaderStage::Compute, m_Results,
                                     nullptr, nullptr });
        setDesc.bindings.push_back({ 6, DescriptorType::UniformBuffer, ShaderStage::Compute, m_Settings, nullptr, nullptr });
        m_Set = device->CreateDescriptorSet(setDesc);
        m_Set->Update();

        ShaderDesc shaderDesc{};
        shaderDesc.stage = ShaderStage::Compute;
        shaderDesc.code = scene.GetPath() == RayTracingSupport::Hardware ? TRACE_RAYS_HARDWARE_SHADER : TRACE_RAYS_SHADER;
        ComputePipelineDesc pipelineDesc;
        pipelineDesc.shader = device->CreateShader(shaderDesc);
        pipelineDesc.descriptorSetLayout = m_Set;
        pipelineDesc.debugName = "Trace rays";
        m_Pipeline = device->CreateComputePipeline(pipelineDesc);
    }

    void SetRays(const Ray* rays, uint32 count) {
        std::vector<GPURay> data(count);
        for (uint32 i = 0; i < count; ++i) {
            data[i] = { rays[i].origin, rays[i].tMin, rays[i].direction, std::min(rays[i].tMax, MAX_DISTANCE) };
        }
        m_Rays->CopyData(data.data(), count * sizeof(GPURay));
        m_Count = count;
    }

    bool Trace(QueryType type, std::vector<GPUResult>& results, float& ms,
               const std::function<void(CommandBuffer&)>& before) {
        if (!m_Pipeline) return false;
        static std::atomic<uint32> nextStamp{ 1 };
        const Settings settings{ m_Count, type, nextStamp++ };
        m_Settings->CopyData(&settings, sizeof(settings));

        ms = 0.0f;
        for (int i = 0; i < REPETITIONS; ++i) {
            auto cmd = m_Device->CreateCommandBuffer();
            cmd->Begin();
            if (before) before(*cmd);
            cmd->BindPipeline(m_Pipeline);
            cmd->BindDescriptorSet(m_Pipeline, m_Set);
            cmd->Dispatch((m_Count + WORKGROUP_SIZE - 1) / WORKGROUP_SIZE);
            cmd->BufferMemoryBarrier(m_Results, BufferAccess::ComputeWrite, BufferAccess::CopyRead);
            cmd->End();
            const auto start = Clock::now();
            m_Device->SubmitAndWait(cmd);
            const float time = MillisecondsSince(start);
            ms = i == 0 ? time : std::min(ms, time);
        }

        const uint64 size = m_Count * sizeof(GPUResult);
        auto cmd = m_Device->CreateCommandBuffer();
        cmd->Begin();
        cmd->CopyBuffer(m_Results, m_Readback, size);
        cmd->BufferMemoryBarrier(m_Readback, BufferAccess::CopyWrite, BufferAccess::HostRead);
        cmd->End();
        m_Device->SubmitAndWait(cmd);

        const void* data = m_Readback->Map();
        if (!data) return false;
        results.resize(m_Count);
        std::memcpy(results.data(), data, size);
        m_Readback->Unmap();
        // Otherwise the shader did not run, and this is whatever the memory held before
        return std::all_of(results.begin(), results.end(),
                           [&](const GPUResult& result) { return result.stamp == settings.stamp; });
    }

private:
    Ref<Buffer> MakeBuffer(uint64 size, BufferUsage usage, MemoryUsage memory) {
        BufferDesc desc{};
        desc.size = size;
        desc.usage = usage;
        desc.memoryUsage = memory;
        return m_Device->CreateBuffer(desc);
    }

    Ref<GraphicsDevice> m_Device;
    uint32 m_Count = 0;
    Ref<Buffer> m_Rays, m_Results, m_Readback, m_Settings;
    Ref<DescriptorSet> m_Set;
    Ref<Pipeline> m_Pipeline;
};

struct CPUResult {
    SceneRayHit hit;
    bool found = false;
    bool shadowed = false;
};

template <typename Function>
void OnAllThreads(size_t count, const Function& function) {
    constexpr size_t CHUNK = 1024;
    std::atomic<size_t> next{ 0 };
    auto trace = [&]() {
        for (size_t start = next.fetch_add(CHUNK); start < count; start = next.fetch_add(CHUNK)) {
            for (size_t i = start; i < std::min(start + CHUNK, count); ++i) function(i);
        }
    };
    std::vector<std::thread> threads;
    for (uint32 i = 1; i < std::max(1u, std::thread::hardware_concurrency()); ++i) threads.emplace_back(trace);
    trace();
    for (std::thread& thread : threads) thread.join();
}

} // namespace

bool CompareWithCPU(const Ref<GraphicsDevice>& device, const RayTracingScene& scene, const SceneBVH& bvh,
                    const std::vector<Ray>& rays, RayTracingComparison& result,
                    const std::function<void(rhi::CommandBuffer&)>& before) {
    result = {};
    if (rays.empty()) return true;

    BatchTracer tracer(device, scene, static_cast<uint32>(std::min<size_t>(rays.size(), BATCH_SIZE)));
    std::vector<GPUResult> closest, any, shadow;
    for (size_t start = 0; start < rays.size(); start += BATCH_SIZE) {
        const uint32 count = static_cast<uint32>(std::min<size_t>(rays.size() - start, BATCH_SIZE));
        float closestMs, anyMs, shadowMs;
        tracer.SetRays(&rays[start], count);
        if (!tracer.Trace(CLOSEST, closest, closestMs, before) || !tracer.Trace(ANY, any, anyMs, before) ||
            !tracer.Trace(SHADOW, shadow, shadowMs, before)) {
            METAGFX_ERROR << "Ray tracing check: the GPU returned no results";
            return false;
        }

        std::vector<CPUResult> expected(count);
        const auto cpuStart = Clock::now();
        OnAllThreads(count, [&](size_t i) { expected[i].found = bvh.Intersect(rays[start + i], expected[i].hit); });
        result.cpuMs += MillisecondsSince(cpuStart);
        OnAllThreads(count, [&](size_t i) { expected[i].shadowed = bvh.Shadowed(rays[start + i]); });
        result.closestMs += closestMs;
        result.anyMs += anyMs;
        result.shadowMs += shadowMs;
        result.rays += count;

        for (uint32 i = 0; i < count; ++i) {
            const GPUResult& gpu = closest[i];
            const SceneRayHit& cpu = expected[i].hit;
            const bool found = gpu.t >= 0.0f;
            result.hits += expected[i].found;
            result.anyHit += found != (any[i].t >= 0.0f);
            result.shadow += expected[i].shadowed != (shadow[i].t >= 0.0f);
            if (found != expected[i].found) {
                ++result.hitOrMiss;
            } else if (found) {
                const bool same = gpu.mesh == cpu.mesh && gpu.triangle == cpu.triangle && gpu.instance == cpu.instance;
                // The error of t depends on the size of the coordinates, so close hits have a large relative one
                const Ray& ray = rays[start + i];
                const float coordinates = glm::length(ray.origin) / glm::length(ray.direction) + cpu.t;
                const float allowed = same ? MAX_ERROR * coordinates : SAME_DISTANCE * cpu.t;
                if (!(std::abs(gpu.t - cpu.t) <= allowed)) {
                    ++result.otherDistance;
                } else if (!same) {
                    ++result.sameDistance;
                } else {
                    result.side += (gpu.frontFace != 0) != cpu.frontFace;
                }
            }
        }
    }
    return true;
}

std::string RayTracingComparison::ToString() const {
    char text[512];
    auto speed = [this](float ms) { return ms > 0.0f ? static_cast<float>(rays) / (ms * 1000.0f) : 0.0f; };
    snprintf(text, sizeof(text),
             "%llu rays, %llu hits\n"
             "GPU closest hit: %.1f ms, %.0f million rays/s\n"
             "GPU any hit:     %.1f ms, %.0f million rays/s\n"
             "GPU shadow:      %.1f ms, %.0f million rays/s\n"
             "CPU:             %.0f ms, %.1f million rays/s\n"
             "Differences\n"
             "  Hit or miss:       %llu\n"
             "  Distance:          %llu\n"
             "  Side:              %llu\n"
             "  Any hit:           %llu\n"
             "  Shadow:            %llu\n"
             "  Equal distance:    %llu (harmless)",
             static_cast<unsigned long long>(rays), static_cast<unsigned long long>(hits),
             closestMs, speed(closestMs), anyMs, speed(anyMs), shadowMs, speed(shadowMs), cpuMs, speed(cpuMs),
             static_cast<unsigned long long>(hitOrMiss), static_cast<unsigned long long>(otherDistance),
             static_cast<unsigned long long>(side), static_cast<unsigned long long>(anyHit),
             static_cast<unsigned long long>(shadow),
             static_cast<unsigned long long>(sameDistance));
    return text;
}

} // namespace metagfx
