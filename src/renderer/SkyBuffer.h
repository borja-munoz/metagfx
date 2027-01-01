// ============================================================================
// src/renderer/SkyBuffer.h
// ============================================================================
#pragma once

#include "metagfx/rhi/Types.h"

namespace metagfx {

class SkyLight;

namespace rhi {
class GraphicsDevice;
}

// The sky for path_scene.glsl. Null gives one without light. Has fewer pixels if the device does not allow a buffer
// for all of them. Waits for the GPU.
Ref<rhi::Buffer> CreateSkyBuffer(rhi::GraphicsDevice& device, const SkyLight* sky);

} // namespace metagfx
