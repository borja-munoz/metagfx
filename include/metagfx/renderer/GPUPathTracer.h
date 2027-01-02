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
    ~GPUPathTracer();

    static constexpr uint32 FRAMES_IN_FLIGHT = 2;
    static constexpr uint32 ROW_STEP = 8;  // Rows are best traced in multiples of this

    // For the path of the scene. The materials need AddLights(). Waits for the GPU, so it must not be called while
    // recording a frame. Null if the device cannot do it.
    static std::unique_ptr<GPUPathTracer> Create(Ref<rhi::GraphicsDevice> device, const RayTracingScene& scene,
                                                 const RayTracingMaterials& materials, const PathTracerLighting& lighting);

    // The HDR image that the samples are added to
    struct Image {
        uint32 width, height;
        Ref<rhi::Buffer> sums;  // vec4 per pixel: the sum of the colors, and the number of samples
        Ref<rhi::DescriptorSet> sets[FRAMES_IN_FLIGHT];
    };
    // Null if an image of this size is not possible
    Ref<Image> CreateImage(uint32 width, uint32 height) const;

    // After moving the instances of both. No frame may be in flight, and images have to be created again.
    void SetScene(const RayTracingScene& scene, const RayTracingMaterials& materials);

    // For the next Trace(). The sky stays as it is. Returns whether the lights are different from before.
    bool SetSmallLights(const PathTracerLighting& lighting);

    // Records one more sample for some rows, once per command buffer and frame. Every row has to get all samples in
    // order, and sample 0 starts a new image. The width and height in the settings can be smaller than those of the
    // image, which then only uses its first pixels. samples and threads are not used.
    void Trace(rhi::CommandBuffer& cmd, uint32 frame, const Image& image, const Camera& camera, const PathTracerSettings& settings,
               uint32 sample, uint32 firstRow, uint32 rowCount);

    // Linear colors so far, first row first. Waits for the GPU.
    std::vector<glm::vec3> Read(const Image& image) const;

    // A whole image, as PathTracer::Render(). Traces it in parts, so that the GPU is never busy for long. Empty if an
    // image of this size is not possible.
    std::vector<glm::vec3> Render(const Camera& camera, const PathTracerSettings& settings,
                                  const std::function<void(float)>& progress = {});

    uint64 GetMemory() const;  // Bytes on the GPU, without the images

private:
    struct SmallLights;
    explicit GPUPathTracer(Ref<rhi::GraphicsDevice> device);

    Ref<rhi::GraphicsDevice> m_Device;
    std::vector<rhi::DescriptorBindingDesc> m_SceneBindings;  // And those of the materials
    bool m_HasGlass = false;

    Ref<rhi::Buffer> m_Sky;
    std::unique_ptr<SmallLights> m_SmallLights;
    struct Frame {
        Ref<rhi::Buffer> settings, lights;
    };
    Frame m_Frames[FRAMES_IN_FLIGHT];
    Ref<rhi::Pipeline> m_Pipeline;
};

} // namespace metagfx
