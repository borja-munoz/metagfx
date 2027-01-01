// ============================================================================
// src/rhi/vulkan/VulkanCommandBuffer.cpp
// ============================================================================
#include "metagfx/core/Logger.h"
#include "metagfx/rhi/vulkan/VulkanAccelerationStructure.h"
#include "metagfx/rhi/vulkan/VulkanCommandBuffer.h"
#include "metagfx/rhi/vulkan/VulkanTexture.h"
#include "metagfx/rhi/vulkan/VulkanBuffer.h"
#include "metagfx/rhi/vulkan/VulkanPipeline.h"
#include "metagfx/rhi/vulkan/VulkanDescriptorSet.h"
#include "metagfx/rhi/DescriptorSet.h"

namespace metagfx {
namespace rhi {

VulkanCommandBuffer::VulkanCommandBuffer(VulkanContext& context, VkCommandPool commandPool)
    : m_Context(context), m_CommandPool(commandPool) {
    
    VkCommandBufferAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    allocInfo.commandPool = commandPool;
    allocInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    allocInfo.commandBufferCount = 1;
    
    VK_CHECK(vkAllocateCommandBuffers(m_Context.device, &allocInfo, &m_CommandBuffer));
}

VulkanCommandBuffer::~VulkanCommandBuffer() {
    for (VkFramebuffer framebuffer : m_Framebuffers) {
        vkDestroyFramebuffer(m_Context.device, framebuffer, nullptr);
    }

    for (VkRenderPass renderPass : m_RenderPasses) {
        vkDestroyRenderPass(m_Context.device, renderPass, nullptr);
    }
    
    if (m_CommandBuffer != VK_NULL_HANDLE) {
        vkFreeCommandBuffers(m_Context.device, m_CommandPool, 1, &m_CommandBuffer);
    }
}

void VulkanCommandBuffer::Begin() {
    VkCommandBufferBeginInfo beginInfo{};
    beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    
    VK_CHECK(vkBeginCommandBuffer(m_CommandBuffer, &beginInfo));
    m_IsRecording = true;
}

void VulkanCommandBuffer::End() {
    VK_CHECK(vkEndCommandBuffer(m_CommandBuffer));
    m_IsRecording = false;
}

void VulkanCommandBuffer::BeginRendering(const std::vector<Ref<Texture>>& colorAttachments,
                                         Ref<Texture> depthAttachment,
                                         const std::vector<ClearValue>& clearValues) {

    // Support both color+depth and depth-only rendering
    bool hasColorAttachment = !colorAttachments.empty();
    std::vector<VkAttachmentDescription> attachments;
    m_PendingSampleBarriers.clear();

    // Sampled attachments stay in their attachment layout until EndRendering, which
    // transitions them for shader reads. Explicit barriers are used instead of subpass
    // dependencies so every render pass stays compatible with the pipelines.
    auto queueSampleBarrier = [this](const VulkanTexture& texture, VkImageAspectFlags aspect,
                                     VkImageLayout oldLayout, VkAccessFlags srcAccess) {
        VkImageMemoryBarrier barrier{};
        barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        barrier.srcAccessMask = srcAccess;
        barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        barrier.oldLayout = oldLayout;
        barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.image = texture.GetImage();
        barrier.subresourceRange.aspectMask = aspect;
        barrier.subresourceRange.levelCount = 1;
        barrier.subresourceRange.layerCount = texture.GetArrayLayers();
        m_PendingSampleBarriers.push_back(barrier);
    };

    // Setup color attachment if provided
    VkAttachmentDescription colorAttachment{};
    VkAttachmentReference colorAttachmentRef{};
    Ref<VulkanTexture> vkTexture;

    if (hasColorAttachment) {
        vkTexture = std::static_pointer_cast<VulkanTexture>(colorAttachments[0]);
        colorAttachment.format = ToVulkanFormat(vkTexture->GetFormat());
        colorAttachment.samples = VK_SAMPLE_COUNT_1_BIT;
        colorAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        colorAttachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        colorAttachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        colorAttachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        colorAttachment.initialLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;  // See the barriers below
        if (vkTexture->IsSampled()) {
            // Offscreen target that will be read by a later pass
            colorAttachment.finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            queueSampleBarrier(*vkTexture, VK_IMAGE_ASPECT_COLOR_BIT,
                               VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                               VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
        } else {
            colorAttachment.finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        }

        colorAttachmentRef.attachment = 0;
        colorAttachmentRef.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

        attachments.push_back(colorAttachment);
    }

    // Setup depth attachment if provided
    VkAttachmentDescription depthAttachmentDesc{};
    VkAttachmentReference depthAttachmentRef{};

    if (depthAttachment) {
        auto vkDepthTexture = std::static_pointer_cast<VulkanTexture>(depthAttachment);
        depthAttachmentDesc.format = ToVulkanFormat(vkDepthTexture->GetFormat());
        depthAttachmentDesc.samples = VK_SAMPLE_COUNT_1_BIT;
        depthAttachmentDesc.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        depthAttachmentDesc.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        depthAttachmentDesc.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        depthAttachmentDesc.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        depthAttachmentDesc.initialLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        depthAttachmentDesc.finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

        if (vkDepthTexture->IsSampled()) {
            queueSampleBarrier(*vkDepthTexture, VK_IMAGE_ASPECT_DEPTH_BIT,
                               VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                               VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);
        }

        attachments.push_back(depthAttachmentDesc);

        // Attachment index depends on whether we have a color attachment
        depthAttachmentRef.attachment = hasColorAttachment ? 1 : 0;
        depthAttachmentRef.layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    }

    VkSubpassDescription subpass{};
    subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpass.colorAttachmentCount = hasColorAttachment ? 1 : 0;
    subpass.pColorAttachments = hasColorAttachment ? &colorAttachmentRef : nullptr;
    if (depthAttachment) {
        subpass.pDepthStencilAttachment = &depthAttachmentRef;
    }

    VkRenderPassCreateInfo renderPassInfo{};
    renderPassInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    renderPassInfo.attachmentCount = static_cast<uint32_t>(attachments.size());
    renderPassInfo.pAttachments = attachments.data();
    renderPassInfo.subpassCount = 1;
    renderPassInfo.pSubpasses = &subpass;
    
    VkRenderPass renderPass = VK_NULL_HANDLE;
    VK_CHECK(vkCreateRenderPass(m_Context.device, &renderPassInfo, nullptr, &renderPass));
    m_RenderPasses.push_back(renderPass);

    // Create framebuffer
    std::vector<VkImageView> framebufferAttachments;
    uint32_t fbWidth, fbHeight;

    if (hasColorAttachment) {
        framebufferAttachments.push_back(vkTexture->GetImageView());
        fbWidth = vkTexture->GetWidth();
        fbHeight = vkTexture->GetHeight();
    }

    if (depthAttachment) {
        auto vkDepthTexture = std::static_pointer_cast<VulkanTexture>(depthAttachment);
        framebufferAttachments.push_back(vkDepthTexture->GetImageView());
        if (!hasColorAttachment) {
            fbWidth = vkDepthTexture->GetWidth();
            fbHeight = vkDepthTexture->GetHeight();
        }
    }

    VkFramebufferCreateInfo framebufferInfo{};
    framebufferInfo.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
    framebufferInfo.renderPass = renderPass;
    framebufferInfo.attachmentCount = static_cast<uint32_t>(framebufferAttachments.size());
    framebufferInfo.pAttachments = framebufferAttachments.data();
    framebufferInfo.width = fbWidth;
    framebufferInfo.height = fbHeight;
    framebufferInfo.layers = 1;
    
    VkFramebuffer framebuffer = VK_NULL_HANDLE;
    VK_CHECK(vkCreateFramebuffer(m_Context.device, &framebufferInfo, nullptr, &framebuffer));
    m_Framebuffers.push_back(framebuffer);

    // Attachments that are reused every frame (depth buffer, shadow map) may still be written or
    // sampled by the previous frame, and a swap chain image read by the display. Wait for that, then
    // change their layout, which discards the old contents. The render pass cannot do it: its own
    // transition would not wait without a subpass dependency.
    std::vector<VkImageMemoryBarrier> barriers;
    const auto addBarrier = [&barriers](const VulkanTexture& texture, VkImageAspectFlags aspect, VkImageLayout layout,
                                        VkAccessFlags writeAccess, VkAccessFlags readAccess) {
        VkImageMemoryBarrier barrier{};
        barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        barrier.srcAccessMask = writeAccess;
        barrier.dstAccessMask = writeAccess | readAccess;
        barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        barrier.newLayout = layout;
        barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.image = texture.GetImage();
        barrier.subresourceRange = { aspect, 0, 1, 0, texture.GetArrayLayers() };
        barriers.push_back(barrier);
    };
    if (hasColorAttachment) {
        addBarrier(*vkTexture, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                   VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_COLOR_ATTACHMENT_READ_BIT);
    }
    if (depthAttachment) {
        addBarrier(*std::static_pointer_cast<VulkanTexture>(depthAttachment), VK_IMAGE_ASPECT_DEPTH_BIT,
                   VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                   VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT);
    }
    vkCmdPipelineBarrier(m_CommandBuffer,
                         VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                         VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT |
                         VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                         VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                         VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                         VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
                         0, 0, nullptr, 0, nullptr, static_cast<uint32_t>(barriers.size()), barriers.data());

    // Begin render pass
    VkRenderPassBeginInfo beginInfo{};
    beginInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    beginInfo.renderPass = renderPass;
    beginInfo.framebuffer = framebuffer;
    beginInfo.renderArea.offset = { 0, 0 };
    beginInfo.renderArea.extent = { fbWidth, fbHeight };

    // Setup clear values
    std::vector<VkClearValue> vkClearValues;
    if (!clearValues.empty()) {
        // For depth-only rendering, the first clear value is the depth clear
        if (!hasColorAttachment && depthAttachment) {
            VkClearValue depthClear{};
            depthClear.depthStencil.depth = clearValues[0].depthStencil.depth;
            depthClear.depthStencil.stencil = clearValues[0].depthStencil.stencil;
            vkClearValues.push_back(depthClear);
        } else if (hasColorAttachment) {
            // For color+depth rendering
            VkClearValue colorClear{};
            colorClear.color = { clearValues[0].color[0], clearValues[0].color[1],
                                clearValues[0].color[2], clearValues[0].color[3] };
            vkClearValues.push_back(colorClear);

            if (depthAttachment && clearValues.size() > 1) {
                VkClearValue depthClear{};
                depthClear.depthStencil.depth = clearValues[1].depthStencil.depth;
                depthClear.depthStencil.stencil = clearValues[1].depthStencil.stencil;
                vkClearValues.push_back(depthClear);
            }
        }
    }

    beginInfo.clearValueCount = static_cast<uint32_t>(vkClearValues.size());
    beginInfo.pClearValues = vkClearValues.data();

    vkCmdBeginRenderPass(m_CommandBuffer, &beginInfo, VK_SUBPASS_CONTENTS_INLINE);
}

void VulkanCommandBuffer::EndRendering() {
    vkCmdEndRenderPass(m_CommandBuffer);

    if (!m_PendingSampleBarriers.empty()) {
        vkCmdPipelineBarrier(m_CommandBuffer,
                             VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                             VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
                             VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                             0, 0, nullptr, 0, nullptr,
                             static_cast<uint32_t>(m_PendingSampleBarriers.size()),
                             m_PendingSampleBarriers.data());
        m_PendingSampleBarriers.clear();
    }
}

void VulkanCommandBuffer::BindPipeline(Ref<Pipeline> pipeline) {
    auto vkPipeline = std::static_pointer_cast<VulkanPipeline>(pipeline);
    vkCmdBindPipeline(m_CommandBuffer, vkPipeline->GetBindPoint(), vkPipeline->GetHandle());
}

void VulkanCommandBuffer::SetViewport(const Viewport& viewport) {
    VkViewport vp{};
    vp.x = viewport.x;
    vp.y = viewport.y;
    vp.width = viewport.width;
    vp.height = viewport.height;
    vp.minDepth = viewport.minDepth;
    vp.maxDepth = viewport.maxDepth;
    
    vkCmdSetViewport(m_CommandBuffer, 0, 1, &vp);
}

void VulkanCommandBuffer::SetScissor(const Rect2D& scissor) {
    VkRect2D sc{};
    sc.offset = { scissor.x, scissor.y };
    sc.extent = { scissor.width, scissor.height };
    
    vkCmdSetScissor(m_CommandBuffer, 0, 1, &sc);
}

void VulkanCommandBuffer::BindVertexBuffer(Ref<Buffer> buffer, uint32 slot, uint64 offset) {
    auto vkBuffer = std::static_pointer_cast<VulkanBuffer>(buffer);
    VkBuffer buffers[] = { vkBuffer->GetHandle() };
    VkDeviceSize offsets[] = { static_cast<VkDeviceSize>(offset) };

    vkCmdBindVertexBuffers(m_CommandBuffer, slot, 1, buffers, offsets);
}

void VulkanCommandBuffer::BindIndexBuffer(Ref<Buffer> buffer, uint64 offset) {
    auto vkBuffer = std::static_pointer_cast<VulkanBuffer>(buffer);
    vkCmdBindIndexBuffer(m_CommandBuffer, vkBuffer->GetHandle(), offset, VK_INDEX_TYPE_UINT32);
}

void VulkanCommandBuffer::Draw(uint32 vertexCount, uint32 instanceCount,
                              uint32 firstVertex, uint32 firstInstance) {
    vkCmdDraw(m_CommandBuffer, vertexCount, instanceCount, firstVertex, firstInstance);
}

void VulkanCommandBuffer::DrawIndexed(uint32 indexCount, uint32 instanceCount,
                                     uint32 firstIndex, int32 vertexOffset,
                                     uint32 firstInstance) {
    vkCmdDrawIndexed(m_CommandBuffer, indexCount, instanceCount, firstIndex, vertexOffset, firstInstance);
}

void VulkanCommandBuffer::Dispatch(uint32 groupsX, uint32 groupsY, uint32 groupsZ) {
    vkCmdDispatch(m_CommandBuffer, groupsX, groupsY, groupsZ);
}

void VulkanCommandBuffer::CopyBuffer(Ref<Buffer> src, Ref<Buffer> dst,
                                    uint64 size, uint64 srcOffset, uint64 dstOffset) {
    auto vkSrc = std::static_pointer_cast<VulkanBuffer>(src);
    auto vkDst = std::static_pointer_cast<VulkanBuffer>(dst);
    
    VkBufferCopy copyRegion{};
    copyRegion.srcOffset = srcOffset;
    copyRegion.dstOffset = dstOffset;
    copyRegion.size = size;
    
    vkCmdCopyBuffer(m_CommandBuffer, vkSrc->GetHandle(), vkDst->GetHandle(), 1, &copyRegion);
}

void VulkanCommandBuffer::CopyTextureToBuffer(Ref<Texture> src, Ref<Buffer> dst, uint32 bytesPerRow) {
    auto vkSrc = std::static_pointer_cast<VulkanTexture>(src);
    auto vkDst = std::static_pointer_cast<VulkanBuffer>(dst);

    // EndRendering has left it ready for shaders, which is also how it must stay
    VkImageMemoryBarrier barrier{};
    barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    barrier.srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
    barrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    barrier.oldLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = vkSrc->GetImage();
    barrier.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    vkCmdPipelineBarrier(m_CommandBuffer, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                         0, 0, nullptr, 0, nullptr, 1, &barrier);

    VkBufferImageCopy region{};
    region.bufferRowLength = bytesPerRow / vkSrc->GetBytesPerPixel();  // In pixels
    region.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
    region.imageExtent = { vkSrc->GetWidth(), vkSrc->GetHeight(), 1 };
    vkCmdCopyImageToBuffer(m_CommandBuffer, vkSrc->GetImage(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                           vkDst->GetHandle(), 1, &region);

    std::swap(barrier.srcAccessMask, barrier.dstAccessMask);
    std::swap(barrier.oldLayout, barrier.newLayout);
    vkCmdPipelineBarrier(m_CommandBuffer, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                         0, 0, nullptr, 0, nullptr, 1, &barrier);
}

void VulkanCommandBuffer::BindDescriptorSet(VkPipelineLayout layout, VkDescriptorSet descriptorSet,
                                            VkPipelineBindPoint bindPoint) {
    vkCmdBindDescriptorSets(m_CommandBuffer, bindPoint,
                           layout, 0, 1, &descriptorSet, 0, nullptr);
}

void VulkanCommandBuffer::PushConstants(VkPipelineLayout layout, VkShaderStageFlags stageFlags,
                                       uint32 offset, uint32 size, const void* data) {
    vkCmdPushConstants(m_CommandBuffer, layout, stageFlags, offset, size, data);
}

void VulkanCommandBuffer::BufferMemoryBarrier(VkBuffer buffer, VkDeviceSize offset, VkDeviceSize size,
                                             VkPipelineStageFlags srcStage, VkPipelineStageFlags dstStage,
                                             VkAccessFlags srcAccess, VkAccessFlags dstAccess) {
    VkBufferMemoryBarrier barrier{};
    barrier.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER;
    barrier.srcAccessMask = srcAccess;
    barrier.dstAccessMask = dstAccess;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.buffer = buffer;
    barrier.offset = offset;
    barrier.size = size;

    vkCmdPipelineBarrier(
        m_CommandBuffer,
        srcStage,
        dstStage,
        0,
        0, nullptr,
        1, &barrier,
        0, nullptr
    );
}

// Abstract interface implementations
void VulkanCommandBuffer::BindDescriptorSet(Ref<Pipeline> pipeline, Ref<DescriptorSet> descriptorSet,
                                            uint32 frameIndex) {
    auto vkPipeline = std::static_pointer_cast<VulkanPipeline>(pipeline);
    VkDescriptorSet vkDescSet = static_cast<VkDescriptorSet>(descriptorSet->GetNativeHandle(frameIndex));
    BindDescriptorSet(vkPipeline->GetLayout(), vkDescSet, vkPipeline->GetBindPoint());
}

void VulkanCommandBuffer::PushConstants(Ref<Pipeline> pipeline, ShaderStage stages,
                                        uint32 offset, uint32 size, const void* data) {
    auto vkPipeline = std::static_pointer_cast<VulkanPipeline>(pipeline);

    // Convert ShaderStage to VkShaderStageFlags
    VkShaderStageFlags vkStages = 0;
    if (static_cast<int>(stages) & static_cast<int>(ShaderStage::Vertex))
        vkStages |= VK_SHADER_STAGE_VERTEX_BIT;
    if (static_cast<int>(stages) & static_cast<int>(ShaderStage::Fragment))
        vkStages |= VK_SHADER_STAGE_FRAGMENT_BIT;
    if (static_cast<int>(stages) & static_cast<int>(ShaderStage::Compute))
        vkStages |= VK_SHADER_STAGE_COMPUTE_BIT;

    PushConstants(vkPipeline->GetLayout(), vkStages, offset, size, data);
}

namespace {

struct AccessScope {
    VkPipelineStageFlags stage;
    VkAccessFlags access;
};

AccessScope ToVulkanAccess(BufferAccess access) {
    switch (access) {
        case BufferAccess::HostWrite:    return { VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_HOST_WRITE_BIT };
        case BufferAccess::HostRead:     return { VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_HOST_READ_BIT };
        case BufferAccess::CopyRead:     return { VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT };
        case BufferAccess::CopyWrite:    return { VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT };
        case BufferAccess::ComputeRead:  return { VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                                                  VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_UNIFORM_READ_BIT };
        case BufferAccess::ComputeWrite: return { VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                                                  VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT };
        case BufferAccess::FragmentRead: return { VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                                                  VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_UNIFORM_READ_BIT };
    }
    return { VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT };
}

} // namespace

void VulkanCommandBuffer::BufferMemoryBarrier(Ref<Buffer> buffer, BufferAccess from, BufferAccess to) {
    const AccessScope source = ToVulkanAccess(from), destination = ToVulkanAccess(to);
    auto vkBuffer = std::static_pointer_cast<VulkanBuffer>(buffer);
    BufferMemoryBarrier(
        vkBuffer->GetHandle(),
        0,
        vkBuffer->GetSize(),
        source.stage,
        destination.stage,
        source.access,
        destination.access
    );
}

void VulkanCommandBuffer::BuildAccelerationStructure(Ref<AccelerationStructure> structure,
                                                     const std::vector<AccelerationStructureInstance>& instances) {
    RecordAccelerationStructure(structure, instances, false);
}

void VulkanCommandBuffer::UpdateAccelerationStructure(Ref<AccelerationStructure> structure,
                                                      const std::vector<AccelerationStructureInstance>& instances) {
    RecordAccelerationStructure(structure, instances, true);
}

void VulkanCommandBuffer::RecordAccelerationStructure(const Ref<AccelerationStructure>& structure,
                                                      const std::vector<AccelerationStructureInstance>& instances,
                                                      bool update) {
    if (!structure) return;
    m_BuildResources.push_back(structure);
    static_cast<VulkanAccelerationStructure*>(structure.get())->Record(m_CommandBuffer, instances, update, m_BuildResources);
}

} // namespace rhi
} // namespace metagfx