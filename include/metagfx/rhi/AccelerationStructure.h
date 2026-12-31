// ============================================================================
// include/metagfx/rhi/AccelerationStructure.h
//
// Hardware ray tracing structures. Only for devices whose DeviceInfo::rayTracing is Hardware:
// the others trace the arrays of SceneBVH from storage buffers.
// ============================================================================
#pragma once

#include "metagfx/core/Types.h"
#include "metagfx/rhi/Types.h"

#include <glm/glm.hpp>
#include <vector>

namespace metagfx {
namespace rhi {

class AccelerationStructure;
class Buffer;

enum class AccelerationStructureLevel {
    Bottom,  // Triangles
    Top      // Instances of bottom-level structures
};

enum class AccelerationStructureFlags {
    None            = 0,
    PreferFastTrace = 1 << 0,
    PreferFastBuild = 1 << 1,  // Not together with PreferFastTrace
    AllowUpdate     = 1 << 2   // Required by CommandBuffer::UpdateAccelerationStructure()
};

inline AccelerationStructureFlags operator|(AccelerationStructureFlags a, AccelerationStructureFlags b) {
    return static_cast<AccelerationStructureFlags>(static_cast<int>(a) | static_cast<int>(b));
}

inline AccelerationStructureFlags operator&(AccelerationStructureFlags a, AccelerationStructureFlags b) {
    return static_cast<AccelerationStructureFlags>(static_cast<int>(a) & static_cast<int>(b));
}

// Indexed triangles, whose front side is the one where they are counterclockwise. Both buffers need
// BufferUsage::AccelerationStructureInput. Offsets are in bytes; offsets and stride must be
// multiples of 4.
struct AccelerationStructureGeometry {
    Ref<Buffer> vertexBuffer;  // Each vertex starts with its position, as three floats
    uint64 vertexOffset = 0;
    uint32 vertexStride = 0;
    uint32 vertexCount = 0;

    Ref<Buffer> indexBuffer;  // 32-bit indices
    uint64 indexOffset = 0;
    uint32 indexCount = 0;

    bool opaque = true;  // Hits need no confirmation by a shader
};

struct AccelerationStructureInstance {
    glm::mat4 transform{ 1.0f };  // Object to world. Must be affine and invertible.
    Ref<AccelerationStructure> bottomLevel;
    uint32 customIndex = 0;  // Given to the shader on a hit. Only 24 bits are available.
    uint8 mask = 0xFF;       // Rays skip the instance unless they share a bit with it
};

struct AccelerationStructureDesc {
    AccelerationStructureLevel level = AccelerationStructureLevel::Bottom;
    AccelerationStructureFlags flags = AccelerationStructureFlags::PreferFastTrace;
    std::vector<AccelerationStructureGeometry> geometries;  // Bottom level
    uint32 maxInstanceCount = 0;                            // Top level
    const char* debugName = nullptr;
};

// Created empty: CommandBuffer::BuildAccelerationStructure() fills it. It keeps the buffers or
// bottom-level structures it was built from alive.
class AccelerationStructure {
public:
    virtual ~AccelerationStructure() = default;

    virtual AccelerationStructureLevel GetLevel() const = 0;
    virtual uint64 GetSize() const = 0;  // Bytes on the GPU

protected:
    AccelerationStructure() = default;
};

} // namespace rhi
} // namespace metagfx
