// ============================================================================
// src/renderer/PathTracedView.cpp
// ============================================================================
#include "metagfx/renderer/PathTracedView.h"

#include "CameraRays.h"
#include "FullscreenPipeline.h"
#include "metagfx/rhi/Buffer.h"
#include "metagfx/rhi/CommandBuffer.h"
#include "metagfx/rhi/DescriptorSet.h"
#include "metagfx/rhi/GraphicsDevice.h"
#include "metagfx/rhi/Pipeline.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace metagfx {

using namespace rhi;

namespace {

const std::vector<uint8> TONE_MAP_SHADER = {
#include "tone_map.frag.spv.inl"
};

// Must match tone_map.frag
struct DrawUniforms {
    glm::uvec2 imageSize;
    glm::vec2 imagePerScreen;
    float exposure;
    uint32 padding[3];
};
static_assert(sizeof(DrawUniforms) == 32);

// Each frame traces as many pixels as fit in this time, up to one sample of the image. Above one frame of a
// 60 Hz screen, since the time between frames is a multiple of those.
constexpr double TARGET_MS = 22.0;
constexpr double TARGET_MOVING_MS = 32.0;  // More, since a sharper image is worth it
constexpr double SMALLEST_BUDGET = 1.0 / 64.0;  // Of the image. Other things can make frames slow too.
constexpr uint32 MAX_REDUCTION = 8;

} // namespace

// Everything that the image depends on, apart from the scene
struct PathTracedView::Inputs {
    CameraRays camera;
    uint32 maxBounces = 0;
    bool exactGlass = false;
    PathTracerSettings::Strategy strategy = PathTracerSettings::Strategy::Both;
};

PathTracedView::PathTracedView() : m_Inputs(new Inputs{}) {}
PathTracedView::~PathTracedView() = default;

std::unique_ptr<PathTracedView> PathTracedView::Create(Ref<GraphicsDevice> device, const RayTracingScene& scene,
                                                       const RayTracingMaterials& materials, const PathTracerLighting& lighting) {
    std::unique_ptr<PathTracedView> view(new PathTracedView());
    view->m_Device = device;
    view->m_Sky = lighting.sky;
    view->m_Tracer = GPUPathTracer::Create(device, scene, materials, lighting);
    if (!view->m_Tracer) return nullptr;
    for (Frame& frame : view->m_Frames) {
        BufferDesc desc{};
        desc.usage = BufferUsage::Uniform;
        desc.memoryUsage = MemoryUsage::CPUToGPU;
        desc.size = sizeof(DrawUniforms);
        frame.settings = device->CreateBuffer(desc);
    }
    if (!view->Prepare(1, 1)) return nullptr;  // The pipeline needs a descriptor set
    view->m_DrawPipeline = CreateFullscreenPipeline(*device, TONE_MAP_SHADER, view->m_Frames[0].set);
    return view->m_DrawPipeline ? std::move(view) : nullptr;
}

void PathTracedView::SetScene(const RayTracingScene& scene, const RayTracingMaterials& materials) {
    m_Tracer->SetScene(scene, materials);
    m_Width = m_Height = 0;  // The images belong to the old one
}

bool PathTracedView::Prepare(uint32 width, uint32 height) {
    if (width == m_Width && height == m_Height) return true;
    m_Device->WaitIdle();  // Frames in flight use the old images
    auto image = m_Tracer->CreateImage(width, height);
    auto coarseImage = m_Tracer->CreateImage((width + 1) / 2, (height + 1) / 2);
    if (!image || !coarseImage) return false;
    m_Image = std::move(image);
    m_CoarseImage = std::move(coarseImage);
    m_Width = width;
    m_Height = height;
    m_Restart = true;
    m_Budget = static_cast<double>(width) * height / 16.0;  // Grows quickly if the GPU can do more
    m_Traced = 0.0;

    for (Frame& frame : m_Frames) {
        const auto createSet = [&](const Ref<Buffer>& sums) {
            DescriptorSetDesc desc;
            desc.bindings = {
                { 0, DescriptorType::UniformBuffer, ShaderStage::Fragment, frame.settings, nullptr, nullptr },
                { 1, DescriptorType::StorageBuffer, ShaderStage::Fragment, sums, nullptr, nullptr },
            };
            auto set = m_Device->CreateDescriptorSet(desc);
            set->Update();
            return set;
        };
        frame.set = createSet(m_Image->sums);
        frame.coarseSet = createSet(m_CoarseImage->sums);
    }
    return true;
}

// From the time between frames, since the GPU decides it if there is much to trace. It is that of an earlier frame, so
// changes are small.
void PathTracedView::UpdateBudget() {
    const Clock::time_point now = Clock::now();
    const double ms = std::chrono::duration<double, std::milli>(now - m_LastFrame).count();
    m_LastFrame = now;
    if (m_Traced == 0.0) return;

    const double pixels = static_cast<double>(m_Width) * m_Height;
    const double most = m_ShowCoarse && m_StillFrames == 0 ? TARGET_MOVING_MS : TARGET_MS;
    if (ms > most) m_Budget *= std::max(std::sqrt(most / ms), 0.5);
    else if (ms < TARGET_MS && m_Traced > 0.5 * m_Budget) m_Budget *= 1.1;  // Otherwise it was not put to the test
    m_Budget = std::clamp(m_Budget, SMALLEST_BUDGET * pixels, pixels);
}

// How much smaller the image has to be for a whole sample per frame
void PathTracedView::ChooseReduction() {
    const double pixels = static_cast<double>(m_Width) * m_Height;
    const auto fits = [&](double budget) { return pixels / (m_Reduction * m_Reduction) <= budget; };
    // During a movement it only gets coarser, so that it does not go back and forth between two
    constexpr uint32 PAUSE = 15;
    if (m_StillFrames >= PAUSE) m_Reduction = 1;
    const double tolerance = m_StillFrames >= PAUSE ? TARGET_MOVING_MS / TARGET_MS : 2.0;
    while (m_Reduction < MAX_REDUCTION && !fits((m_Reduction == 1 ? 1.01 : tolerance) * m_Budget)) ++m_Reduction;
}

void PathTracedView::Trace(CommandBuffer& cmd, uint32 frame, const Camera& camera, const PathTracerSettings& settings,
                           const PathTracerLighting& lighting) {
    UpdateBudget();
    m_Traced = 0.0;

    const Inputs inputs{ CameraRays(camera, m_Width, m_Height), settings.maxBounces, settings.exactGlass, settings.strategy };
    const bool newLights = m_Tracer->SetSmallLights(lighting);
    const bool changed = m_Restart || newLights || std::memcmp(&inputs.camera, &m_Inputs->camera, sizeof(CameraRays)) != 0 ||
                         inputs.maxBounces != m_Inputs->maxBounces || inputs.exactGlass != m_Inputs->exactGlass ||
                         inputs.strategy != m_Inputs->strategy;
    *m_Inputs = inputs;
    m_Restart = false;

    PathTracerSettings part = settings;
    part.width = m_Width;
    part.height = m_Height;
    if (changed) {
        m_Samples = 0;
        m_NextRow = 0;
        m_LastSample = Clock::now();
        ChooseReduction();
        m_StillFrames = 0;
        const uint32 reduction = m_Reduction;
        if (reduction > 1) {
            part.width = (m_Width + reduction - 1) / reduction;
            part.height = (m_Height + reduction - 1) / reduction;
            cmd.BufferMemoryBarrier(m_CoarseImage->sums, BufferAccess::FragmentRead, BufferAccess::ComputeWrite);
            m_Tracer->Trace(cmd, frame, *m_CoarseImage, camera, part, 0, 0, part.height);
            cmd.BufferMemoryBarrier(m_CoarseImage->sums, BufferAccess::ComputeWrite, BufferAccess::FragmentRead);
            m_ShowCoarse = true;
            m_Traced = static_cast<double>(part.width) * part.height;
            return;
        }
    } else {
        ++m_StillFrames;
        if (settings.samples > 0 && m_Samples >= settings.samples) return;
    }

    uint32 rows = m_Height;
    if (m_Budget < static_cast<double>(m_Width) * m_Height) {
        const uint32 steps = static_cast<uint32>(m_Budget / m_Width / GPUPathTracer::ROW_STEP);
        rows = std::max(steps, 1u) * GPUPathTracer::ROW_STEP;
    }
    if (changed) rows = m_Height;  // The old image must not stay
    rows = std::min(rows, m_Height - m_NextRow);
    cmd.BufferMemoryBarrier(m_Image->sums, BufferAccess::FragmentRead, BufferAccess::ComputeWrite);
    m_Tracer->Trace(cmd, frame, *m_Image, camera, part, m_Samples, m_NextRow, rows);
    cmd.BufferMemoryBarrier(m_Image->sums, BufferAccess::ComputeWrite, BufferAccess::FragmentRead);
    m_Traced = static_cast<double>(m_Width) * rows;
    m_NextRow += rows;
    if (m_NextRow < m_Height) return;

    m_NextRow = 0;
    m_ShowCoarse = false;  // Until here, the coarse image is the only complete one
    ++m_Samples;
    const Clock::time_point now = Clock::now();
    if (m_Samples > 1) m_SampleMs = std::chrono::duration<float, std::milli>(now - m_LastSample).count();
    m_LastSample = now;
}

void PathTracedView::Draw(CommandBuffer& cmd, uint32 frameIndex, float exposure) {
    Frame& frame = m_Frames[frameIndex];
    DrawUniforms uniforms{};
    uniforms.imageSize = { m_Width, m_Height };
    if (m_ShowCoarse) uniforms.imageSize = (uniforms.imageSize + m_Reduction - 1u) / m_Reduction;
    uniforms.imagePerScreen = glm::vec2(uniforms.imageSize) / glm::vec2(m_Width, m_Height);
    uniforms.exposure = exposure;
    frame.settings->CopyData(&uniforms, sizeof(uniforms));
    cmd.BindPipeline(m_DrawPipeline);
    cmd.BindDescriptorSet(m_DrawPipeline, m_ShowCoarse ? frame.coarseSet : frame.set);
    cmd.Draw(3);
}

uint64 PathTracedView::GetMemory() const {
    return m_Tracer->GetMemory() + m_Image->sums->GetSize() + m_CoarseImage->sums->GetSize();
}

} // namespace metagfx
