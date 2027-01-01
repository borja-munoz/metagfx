// ============================================================================
// include/metagfx/rhi/vulkan/VulkanPipeline.h
// ============================================================================
#pragma once

#include "metagfx/rhi/Pipeline.h"
#include "VulkanTypes.h"

namespace metagfx {
namespace rhi {

class VulkanDescriptorSetLayout;

class VulkanPipeline : public Pipeline {
public:
    VulkanPipeline(VulkanContext& context, const PipelineDesc& desc, 
                   VkRenderPass renderPass, Ref<VulkanDescriptorSetLayout> descriptorSetLayout);
    VulkanPipeline(VulkanContext& context, const ComputePipelineDesc& desc);
    ~VulkanPipeline() override;

    bool IsCompute() const override { return m_BindPoint == VK_PIPELINE_BIND_POINT_COMPUTE; }

    // Vulkan-specific
    VkPipeline GetHandle() const { return m_Pipeline; }
    VkPipelineLayout GetLayout() const { return m_Layout; }
    VkPipelineBindPoint GetBindPoint() const { return m_BindPoint; }

private:
    VulkanContext& m_Context;
    VkPipeline m_Pipeline = VK_NULL_HANDLE;
    Ref<VulkanDescriptorSetLayout> m_DescriptorSetLayout;  // Must exist while the pipeline is used
    VkPipelineLayout m_Layout = VK_NULL_HANDLE;
    VkPipelineBindPoint m_BindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
};

} // namespace rhi
} // namespace metagfx

