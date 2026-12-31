// ============================================================================
// src/renderer/BufferUpload.h
// ============================================================================
#pragma once

#include "metagfx/rhi/Types.h"

#include <vector>

namespace metagfx {

namespace rhi {
class GraphicsDevice;
}

struct BufferUpload {
    const void* data;
    uint64 size;
    const char* name;
    Ref<rhi::Buffer>* buffer;
};

// Creates storage buffers in GPU memory for compute shaders, and waits until they are filled.
// Returns false, without changing anything, if one is too large for the device.
bool UploadStorageBuffers(rhi::GraphicsDevice& device, const std::vector<BufferUpload>& uploads);

} // namespace metagfx
