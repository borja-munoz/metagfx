// ============================================================================
// include/metagfx/rhi/CommandBuffer.h
// ============================================================================
#pragma once

#include "metagfx/core/Types.h"
#include "metagfx/rhi/AccelerationStructure.h"
#include "metagfx/rhi/Types.h"

namespace metagfx {
namespace rhi {

// Forward declarations
class Pipeline;
class DescriptorSet;
class Buffer;
class Texture;

class CommandBuffer {
public:
    virtual ~CommandBuffer() = default;
    
    // Command recording
    virtual void Begin() = 0;
    virtual void End() = 0;
    
    // Render pass commands
    virtual void BeginRendering(const std::vector<Ref<Texture>>& colorAttachments,
                                Ref<Texture> depthAttachment,
                                const std::vector<ClearValue>& clearValues) = 0;
    virtual void EndRendering() = 0;
    
    // Pipeline binding. Compute pipelines are bound outside BeginRendering/EndRendering, and
    // before their descriptor set.
    virtual void BindPipeline(Ref<Pipeline> pipeline) = 0;
    
    // Viewport and scissor
    virtual void SetViewport(const Viewport& viewport) = 0;
    virtual void SetScissor(const Rect2D& scissor) = 0;
    
    // Vertex and index buffers
    // slot: vertex buffer binding slot (0 = per-vertex, 1 = per-instance)
    virtual void BindVertexBuffer(Ref<Buffer> buffer, uint32 slot = 0, uint64 offset = 0) = 0;
    virtual void BindIndexBuffer(Ref<Buffer> buffer, uint64 offset = 0) = 0;
    
    // Draw commands
    virtual void Draw(uint32 vertexCount, uint32 instanceCount = 1,
                     uint32 firstVertex = 0, uint32 firstInstance = 0) = 0;
    virtual void DrawIndexed(uint32 indexCount, uint32 instanceCount = 1,
                            uint32 firstIndex = 0, int32 vertexOffset = 0,
                            uint32 firstInstance = 0) = 0;
    
    // Compute. Sizes are in workgroups, whose own size is set by the shader.
    virtual void Dispatch(uint32 groupsX, uint32 groupsY = 1, uint32 groupsZ = 1) = 0;

    // Copy commands
    virtual void CopyBuffer(Ref<Buffer> src, Ref<Buffer> dst,
                           uint64 size, uint64 srcOffset = 0, uint64 dstOffset = 0) = 0;

    // Copies a whole 2D color texture (first mip level), outside BeginRendering/EndRendering. It needs
    // the usages Sampled and TransferSrc, and to have been rendered to. bytesPerRow: a multiple of 256.
    virtual void CopyTextureToBuffer(Ref<Texture> src, Ref<Buffer> dst, uint32 bytesPerRow) = 0;

    // Descriptor set binding
    virtual void BindDescriptorSet(Ref<Pipeline> pipeline, Ref<DescriptorSet> descriptorSet,
                                   uint32 frameIndex = 0) = 0;

    // Push constants (uniform data pushed directly without descriptor sets)
    virtual void PushConstants(Ref<Pipeline> pipeline, ShaderStage stages,
                               uint32 offset, uint32 size, const void* data) = 0;

    // Makes earlier writes to a buffer visible to later commands, or to the CPU (HostRead).
    // Not inside BeginRendering/EndRendering. Only Vulkan needs it, but call it for every backend.
    virtual void BufferMemoryBarrier(Ref<Buffer> buffer, BufferAccess from = BufferAccess::HostWrite,
                                     BufferAccess to = BufferAccess::FragmentRead) = 0;

    // Acceleration structures (outside BeginRendering/EndRendering). Later commands see the
    // result without a barrier. The instances are for the top level only, and are copied.
    virtual void BuildAccelerationStructure(Ref<AccelerationStructure> structure,
                                            const std::vector<AccelerationStructureInstance>& instances = {});

    // Faster than building again, but tracing slows down as things move away from where they were.
    // Only positions and instances can change, not their number or the indices.
    virtual void UpdateAccelerationStructure(Ref<AccelerationStructure> structure,
                                             const std::vector<AccelerationStructureInstance>& instances = {});

protected:
    CommandBuffer() = default;
};

} // namespace rhi
} // namespace metagfx
