// ============================================================================
// include/metagfx/renderer/GPUPathTracer.h
// The path tracer in a compute shader. Follows the same paths as the one on the CPU (PathTracer.h).
// ============================================================================
#pragma once

#include "metagfx/core/Types.h"
#include "metagfx/renderer/PathTracer.h"
#include "metagfx/rhi/Types.h"

#include <glm/glm.hpp>
#include <functional>
#include <memory>
#include <vector>

namespace metagfx {

class Camera;
class RayTracingMaterials;
class RayTracingScene;

namespace rhi {
class Buffer;
class CommandBuffer;
class DescriptorSet;
class GraphicsDevice;
class Pipeline;
}

class GPUPathTracer {
public:
    static constexpr uint32 FRAMES_IN_FLIGHT = 2;
    static constexpr uint32 ROW_STEP = 8;  // Rows are best traced in multiples of this

    // For the path of the scene. The materials need AddLights(). Waits for the GPU, so it must not be called while
    // recording a frame. Null if the device cannot do it.
    static std::unique_ptr<GPUPathTracer> Create(Ref<rhi::GraphicsDevice> device, const RayTracingScene& scene,
                                                 const RayTracingMaterials& materials, const PathTracerLighting& lighting);

    // After moving the instances of both. No frame may be in flight.
    void SetScene(const RayTracingScene& scene, const RayTracingMaterials& materials);

    // Before recording a frame. A new size loses the image. Returns false if an image of this size is not possible.
    bool Resize(uint32 width, uint32 height);

    // Records one more sample for some rows, once per command buffer. Every row has to get all samples in order, and
    // sample 0 starts a new image. Of the settings, width, height, samples and threads are not used.
    void Trace(rhi::CommandBuffer& cmd, uint32 frame, const Camera& camera, const PathTracerSettings& settings, uint32 sample,
               uint32 firstRow, uint32 rowCount);

    // Linear colors so far, first row first. Waits for the GPU.
    std::vector<glm::vec3> Read() const;

    // A whole image, as PathTracer::Render(). Traces it in parts, so that the GPU is never busy for long. Empty if an
    // image of this size is not possible.
    std::vector<glm::vec3> Render(const Camera& camera, const PathTracerSettings& settings,
                                  const std::function<void(float)>& progress = {});

    uint64 GetMemory() const;  // Bytes on the GPU

private:
    explicit GPUPathTracer(Ref<rhi::GraphicsDevice> device) : m_Device(std::move(device)) {}
    void CreateDescriptorSets();

    Ref<rhi::GraphicsDevice> m_Device;
    std::vector<rhi::DescriptorBindingDesc> m_SceneBindings;  // And those of the materials
    bool m_HasGlass = false;

    uint32 m_Width = 0, m_Height = 0;
    Ref<rhi::Buffer> m_Sky;
    Ref<rhi::Buffer> m_SmallLights;
    Ref<rhi::Buffer> m_Sums;  // Colors, and the number of samples
    struct Frame {
        Ref<rhi::Buffer> settings;
        Ref<rhi::DescriptorSet> set;
    };
    Frame m_Frames[FRAMES_IN_FLIGHT];
    Ref<rhi::Pipeline> m_Pipeline;
};

} // namespace metagfx
