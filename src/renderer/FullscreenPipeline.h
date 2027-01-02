// ============================================================================
// src/renderer/FullscreenPipeline.h
// ============================================================================
#pragma once

#include "metagfx/rhi/Types.h"

#include <vector>

namespace metagfx {

namespace rhi {
class DescriptorSet;
class GraphicsDevice;
class Pipeline;
}

// Draws one triangle over the whole target, which needs a depth buffer. The fragment shader gets no inputs.
// Changes the active descriptor set layout of the device.
Ref<rhi::Pipeline> CreateFullscreenPipeline(rhi::GraphicsDevice& device, const std::vector<uint8>& fragmentCode,
                                            const Ref<rhi::DescriptorSet>& layout);

} // namespace metagfx
