// ============================================================================
// src/rhi/AccelerationStructure.cpp
// Behavior of backends without hardware ray tracing
// ============================================================================
#include "metagfx/rhi/AccelerationStructure.h"
#include "metagfx/core/Logger.h"
#include "metagfx/rhi/CommandBuffer.h"
#include "metagfx/rhi/GraphicsDevice.h"

namespace metagfx {
namespace rhi {

Ref<AccelerationStructure> GraphicsDevice::CreateAccelerationStructure(const AccelerationStructureDesc&) {
    METAGFX_ERROR << "Acceleration structures are not supported by this device";
    return nullptr;
}

void CommandBuffer::BuildAccelerationStructure(Ref<AccelerationStructure>,
                                               const std::vector<AccelerationStructureInstance>&) {
    METAGFX_ERROR << "Acceleration structures are not supported by this device";
}

void CommandBuffer::UpdateAccelerationStructure(Ref<AccelerationStructure>,
                                                const std::vector<AccelerationStructureInstance>&) {
    METAGFX_ERROR << "Acceleration structures are not supported by this device";
}

} // namespace rhi
} // namespace metagfx
