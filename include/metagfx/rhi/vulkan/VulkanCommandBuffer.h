// ============================================================================
// include/metagfx/rhi/vulkan/VulkanCommandBuffer.h
// ============================================================================
#pragma once

#include "metagfx/rhi/CommandBuffer.h"
#include "VulkanTypes.h"

#include <memory>

namespace metagfx {
namespace rhi {

class VulkanCommandBuffer : public CommandBuffer {
public:
    VulkanCommandBuffer(VulkanContext& context, VkCommandPool commandPool);
    ~VulkanCommandBuffer() override;

    void Begin() override;
    void End() override;
    
    void BeginRendering(const std::vector<Ref<Texture>>& colorAttachments,
                       Ref<Texture> depthAttachment,
                       const std::vector<ClearValue>& clearValues) override;
    void EndRendering() override;
    
    void BindPipeline(Ref<Pipeline> pipeline) override;
    void SetViewport(const Viewport& viewport) override;
    void SetScissor(const Rect2D& scissor) override;
    
    void BindVertexBuffer(Ref<Buffer> buffer, uint32 slot = 0, uint64 offset = 0) override;
    void BindIndexBuffer(Ref<Buffer> buffer, uint64 offset = 0) override;
    
    void Draw(uint32 vertexCount, uint32 instanceCount = 1,
             uint32 firstVertex = 0, uint32 firstInstance = 0) override;
    void DrawIndexed(uint32 indexCount, uint32 instanceCount = 1,
                    uint32 firstIndex = 0, int32 vertexOffset = 0,
                    uint32 firstInstance = 0) override;
    
    void Dispatch(uint32 groupsX, uint32 groupsY = 1, uint32 groupsZ = 1) override;

    void CopyBuffer(Ref<Buffer> src, Ref<Buffer> dst,
                   uint64 size, uint64 srcOffset = 0, uint64 dstOffset = 0) override;
    void CopyTextureToBuffer(Ref<Texture> src, Ref<Buffer> dst, uint32 bytesPerRow) override;

    // Abstract interface implementations
    void BindDescriptorSet(Ref<Pipeline> pipeline, Ref<DescriptorSet> descriptorSet,
                           uint32 frameIndex = 0) override;
    void PushConstants(Ref<Pipeline> pipeline, ShaderStage stages,
                       uint32 offset, uint32 size, const void* data) override;
    void BufferMemoryBarrier(Ref<Buffer> buffer, BufferAccess from = BufferAccess::HostWrite,
                             BufferAccess to = BufferAccess::FragmentRead) override;

    void BuildAccelerationStructure(Ref<AccelerationStructure> structure,
                                    const std::vector<AccelerationStructureInstance>& instances = {}) override;
    void UpdateAccelerationStructure(Ref<AccelerationStructure> structure,
                                     const std::vector<AccelerationStructureInstance>& instances = {}) override;

    // Vulkan-specific
    VkCommandBuffer GetHandle() const { return m_CommandBuffer; }

    // Vulkan-specific overloads (for backward compatibility)
    void BindDescriptorSet(VkPipelineLayout layout, VkDescriptorSet descriptorSet,
                           VkPipelineBindPoint bindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS);
    void PushConstants(VkPipelineLayout layout, VkShaderStageFlags stageFlags,
                      uint32 offset, uint32 size, const void* data);
    void BufferMemoryBarrier(VkBuffer buffer, VkDeviceSize offset, VkDeviceSize size,
                            VkPipelineStageFlags srcStage, VkPipelineStageFlags dstStage,
                            VkAccessFlags srcAccess, VkAccessFlags dstAccess);

private:
    void RecordAccelerationStructure(const Ref<AccelerationStructure>& structure,
                                     const std::vector<AccelerationStructureInstance>& instances, bool update);

    VulkanContext& m_Context;
    VkCommandPool m_CommandPool;
    VkCommandBuffer m_CommandBuffer = VK_NULL_HANDLE;

    // One entry per BeginRendering call; destroyed with the command buffer, which the
    // device keeps alive until the GPU has finished executing it.
    std::vector<VkRenderPass> m_RenderPasses;
    std::vector<VkFramebuffer> m_Framebuffers;
    std::vector<std::shared_ptr<void>> m_BuildResources;  // The same, for acceleration structures

    // Attachments of the active pass that must become shader-readable in EndRendering
    std::vector<VkImageMemoryBarrier> m_PendingSampleBarriers;
    bool m_IsRecording = false;
};

} // namespace rhi
} // namespace metagfx