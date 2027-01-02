// ============================================================================
// include/metagfx/renderer/PathTracedView.h
// Shows the path-traced scene, with more and more samples for as long as nothing changes
// ============================================================================
#pragma once

#include "metagfx/core/Types.h"
#include "metagfx/renderer/GPUPathTracer.h"
#include "metagfx/rhi/Types.h"

#include <chrono>
#include <memory>

namespace metagfx {

class PathTracedView {
public:
    // As GPUPathTracer::Create()
    static std::unique_ptr<PathTracedView> Create(Ref<rhi::GraphicsDevice> device, const RayTracingScene& scene,
                                                  const RayTracingMaterials& materials, const PathTracerLighting& lighting);
    ~PathTracedView();

    // After moving the instances of both, or changing the materials. No frame may be in flight.
    void SetScene(const RayTracingScene& scene, const RayTracingMaterials& materials);

    // Before recording a frame. Returns false if an image of this size is not possible.
    bool Prepare(uint32 width, uint32 height);

    // Outside of rendering. Starts again if the camera, the settings or the lights are not those of the frame before.
    // Stops after settings.samples, and 0 stands for no limit. The sky cannot change.
    void Trace(rhi::CommandBuffer& cmd, uint32 frame, const Camera& camera, const PathTracerSettings& settings,
               const PathTracerLighting& lighting);

    // While rendering to a target of the size given to Prepare(), with a depth buffer
    void Draw(rhi::CommandBuffer& cmd, uint32 frame, float exposure);

    void Restart() { m_Restart = true; }
    const Ref<const SkyLight>& GetSky() const { return m_Sky; }
    // The linear colors so far, in the size given to Prepare(). Waits for the GPU. Only complete after the first sample.
    std::vector<glm::vec3> Read() const { return m_Tracer->Read(*m_Image); }
    glm::uvec2 GetSize() const { return { m_Width, m_Height }; }
    uint32 GetSamples() const { return m_Samples; }  // That all pixels have
    float GetSampleMs() const { return m_SampleMs; }  // Between the last two
    uint64 GetMemory() const;  // Bytes on the GPU

private:
    using Clock = std::chrono::steady_clock;
    struct Inputs;

    PathTracedView();
    void UpdateBudget();
    void ChooseReduction();

    Ref<rhi::GraphicsDevice> m_Device;
    std::unique_ptr<GPUPathTracer> m_Tracer;
    Ref<const SkyLight> m_Sky;
    std::unique_ptr<Inputs> m_Inputs;  // Of the image

    uint32 m_Width = 0, m_Height = 0;
    Ref<GPUPathTracer::Image> m_Image;
    Ref<GPUPathTracer::Image> m_CoarseImage;  // While moving, if a sample takes too long
    struct Frame {
        Ref<rhi::Buffer> settings;
        Ref<rhi::DescriptorSet> set, coarseSet;
    };
    Frame m_Frames[GPUPathTracer::FRAMES_IN_FLIGHT];
    Ref<rhi::Pipeline> m_DrawPipeline;

    bool m_Restart = true;
    uint32 m_Samples = 0;
    uint32 m_NextRow = 0;  // Of the sample after those
    uint32 m_Reduction = 1;  // Of the width and height while moving
    uint32 m_StillFrames = 0;  // Since the last change
    bool m_ShowCoarse = false;

    double m_Budget = 0.0;  // Pixels per frame
    double m_Traced = 0.0;  // In the last frame, 0 if it was not this view
    Clock::time_point m_LastFrame, m_LastSample;
    float m_SampleMs = 0.0f;
};

} // namespace metagfx
