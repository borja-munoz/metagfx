// ============================================================================
// src/rhi/vulkan/VulkanPipeline.cpp
// ============================================================================
#include "metagfx/core/Logger.h"
#include "metagfx/rhi/vulkan/VulkanPipeline.h"
#include "metagfx/rhi/vulkan/VulkanDescriptorSet.h"
#include "metagfx/rhi/vulkan/VulkanShader.h"

namespace metagfx {
namespace rhi {

VulkanPipeline::VulkanPipeline(VulkanContext& context, const PipelineDesc& desc, 
                               VkRenderPass renderPass, Ref<VulkanDescriptorSetLayout> descriptorSetLayout)
    : m_Context(context), m_DescriptorSetLayout(std::move(descriptorSetLayout)) {
    
    // Shader stages
    auto vertShader = std::static_pointer_cast<VulkanShader>(desc.vertexShader);
    auto fragShader = std::static_pointer_cast<VulkanShader>(desc.fragmentShader);
    
    VkPipelineShaderStageCreateInfo vertShaderStageInfo{};
    vertShaderStageInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    vertShaderStageInfo.stage = VK_SHADER_STAGE_VERTEX_BIT;
    vertShaderStageInfo.module = vertShader->GetModule();
    vertShaderStageInfo.pName = vertShader->GetEntryPoint().c_str();
    
    VkPipelineShaderStageCreateInfo fragShaderStageInfo{};
    fragShaderStageInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    fragShaderStageInfo.stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    fragShaderStageInfo.module = fragShader->GetModule();
    fragShaderStageInfo.pName = fragShader->GetEntryPoint().c_str();
    
    VkPipelineShaderStageCreateInfo shaderStages[] = { vertShaderStageInfo, fragShaderStageInfo };
    
    // Vertex input — use vertexInputState (multi-binding) if available, else fall back to vertexInput
    const auto& attributes = !desc.vertexInputState.attributes.empty()
        ? desc.vertexInputState.attributes
        : desc.vertexInput.attributes;
    const auto& bindings = desc.vertexInputState.bindings;

    std::vector<VkVertexInputAttributeDescription> attributeDescs;
    for (const auto& attr : attributes) {
        VkVertexInputAttributeDescription attrDesc{};
        attrDesc.location = attr.location;
        attrDesc.binding  = attr.binding;
        attrDesc.format   = ToVulkanFormat(attr.format);
        attrDesc.offset   = attr.offset;
        attributeDescs.push_back(attrDesc);
    }

    std::vector<VkVertexInputBindingDescription> bindingDescs;
    if (!bindings.empty()) {
        for (const auto& b : bindings) {
            VkVertexInputBindingDescription bd{};
            bd.binding   = b.binding;
            bd.stride    = b.stride;
            bd.inputRate = (b.inputRate == VertexInputRate::Instance)
                               ? VK_VERTEX_INPUT_RATE_INSTANCE
                               : VK_VERTEX_INPUT_RATE_VERTEX;
            bindingDescs.push_back(bd);
        }
    } else {
        VkVertexInputBindingDescription bd{};
        bd.binding   = 0;
        bd.stride    = desc.vertexInput.stride;
        bd.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;
        bindingDescs.push_back(bd);
    }

    VkPipelineVertexInputStateCreateInfo vertexInputInfo{};
    vertexInputInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vertexInputInfo.vertexBindingDescriptionCount   = static_cast<uint32>(bindingDescs.size());
    vertexInputInfo.pVertexBindingDescriptions      = bindingDescs.data();
    vertexInputInfo.vertexAttributeDescriptionCount = static_cast<uint32>(attributeDescs.size());
    vertexInputInfo.pVertexAttributeDescriptions    = attributeDescs.data();
    
    // Input assembly
    VkPipelineInputAssemblyStateCreateInfo inputAssembly{};
    inputAssembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    inputAssembly.topology = ToVulkanTopology(desc.topology);
    inputAssembly.primitiveRestartEnable = VK_FALSE;
    
    // Viewport and scissor (dynamic)
    VkPipelineViewportStateCreateInfo viewportState{};
    viewportState.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    viewportState.viewportCount = 1;
    viewportState.scissorCount = 1;
    
    // Rasterization
    VkPipelineRasterizationStateCreateInfo rasterizer{};
    rasterizer.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rasterizer.depthClampEnable = desc.rasterization.depthClampEnable ? VK_TRUE : VK_FALSE;
    rasterizer.rasterizerDiscardEnable = VK_FALSE;
    rasterizer.polygonMode = ToVulkanPolygonMode(desc.rasterization.polygonMode);
    rasterizer.lineWidth = desc.rasterization.lineWidth;
    rasterizer.cullMode = ToVulkanCullMode(desc.rasterization.cullMode);
    rasterizer.frontFace = ToVulkanFrontFace(desc.rasterization.frontFace);
    rasterizer.depthBiasEnable = desc.rasterization.depthBiasEnable ? VK_TRUE : VK_FALSE;
    
    // Multisampling
    VkPipelineMultisampleStateCreateInfo multisampling{};
    multisampling.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    multisampling.sampleShadingEnable = VK_FALSE;
    multisampling.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    
    // Depth stencil
    VkPipelineDepthStencilStateCreateInfo depthStencil{};
    depthStencil.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    depthStencil.depthTestEnable = desc.depthStencil.depthTestEnable ? VK_TRUE : VK_FALSE;
    depthStencil.depthWriteEnable = desc.depthStencil.depthWriteEnable ? VK_TRUE : VK_FALSE;
    depthStencil.depthCompareOp = ToVulkanCompareOp(desc.depthStencil.depthCompareOp);
    depthStencil.stencilTestEnable = desc.depthStencil.stencilTestEnable ? VK_TRUE : VK_FALSE;
    
    // Color blending
    VkPipelineColorBlendAttachmentState colorBlendAttachment{};
    colorBlendAttachment.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                                          VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    if (!desc.colorWriteEnable) colorBlendAttachment.colorWriteMask = 0;
    colorBlendAttachment.blendEnable = VK_FALSE;
    
    VkPipelineColorBlendStateCreateInfo colorBlending{};
    colorBlending.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    colorBlending.logicOpEnable = VK_FALSE;
    colorBlending.attachmentCount = desc.depthOnly ? 0 : 1;
    colorBlending.pAttachments = desc.depthOnly ? nullptr : &colorBlendAttachment;
    
    // Dynamic state
    VkDynamicState dynamicStates[] = {
        VK_DYNAMIC_STATE_VIEWPORT,
        VK_DYNAMIC_STATE_SCISSOR
    };
    
    VkPipelineDynamicStateCreateInfo dynamicState{};
    dynamicState.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dynamicState.dynamicStateCount = 2;
    dynamicState.pDynamicStates = dynamicStates;
    
    // Pipeline layout with push constants for camera position and material flags
    VkPushConstantRange pushConstantRange{};
    pushConstantRange.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    pushConstantRange.offset = 0;
    pushConstantRange.size = 40;  // Model shader block: vec4 cameraPosition + 6 scalars

    VkPipelineLayoutCreateInfo pipelineLayoutInfo{};
    pipelineLayoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;

    const VkDescriptorSetLayout setLayout = m_DescriptorSetLayout ? m_DescriptorSetLayout->GetHandle() : VK_NULL_HANDLE;
    if (setLayout != VK_NULL_HANDLE) {
        METAGFX_INFO << "Pipeline using descriptor set layout: " << setLayout;
        pipelineLayoutInfo.setLayoutCount = 1;
        pipelineLayoutInfo.pSetLayouts = &setLayout;
    } else {
        METAGFX_WARN << "Pipeline created WITHOUT descriptor set layout!";
        pipelineLayoutInfo.setLayoutCount = 0;
    }

    pipelineLayoutInfo.pushConstantRangeCount = 1;
    pipelineLayoutInfo.pPushConstantRanges = &pushConstantRange;

    VK_CHECK(vkCreatePipelineLayout(m_Context.device, &pipelineLayoutInfo, nullptr, &m_Layout));
    
    // Create graphics pipeline
    VkGraphicsPipelineCreateInfo pipelineInfo{};
    pipelineInfo.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    pipelineInfo.stageCount = 2;
    pipelineInfo.pStages = shaderStages;
    pipelineInfo.pVertexInputState = &vertexInputInfo;
    pipelineInfo.pInputAssemblyState = &inputAssembly;
    pipelineInfo.pViewportState = &viewportState;
    pipelineInfo.pRasterizationState = &rasterizer;
    pipelineInfo.pMultisampleState = &multisampling;
    pipelineInfo.pDepthStencilState = &depthStencil;
    pipelineInfo.pColorBlendState = &colorBlending;
    pipelineInfo.pDynamicState = &dynamicState;
    pipelineInfo.layout = m_Layout;
    pipelineInfo.renderPass = renderPass;
    pipelineInfo.subpass = 0;
    
    VK_CHECK(vkCreateGraphicsPipelines(m_Context.device, VK_NULL_HANDLE, 1, &pipelineInfo, nullptr, &m_Pipeline));
    
    METAGFX_DEBUG << "Vulkan graphics pipeline created";
}

VulkanPipeline::VulkanPipeline(VulkanContext& context, const ComputePipelineDesc& desc)
    : m_Context(context), m_BindPoint(VK_PIPELINE_BIND_POINT_COMPUTE) {

    VkDescriptorSetLayout setLayout = VK_NULL_HANDLE;
    if (desc.descriptorSetLayout) {
        m_DescriptorSetLayout = std::static_pointer_cast<VulkanDescriptorSet>(desc.descriptorSetLayout)->GetLayout();
        setLayout = m_DescriptorSetLayout->GetHandle();
    }

    VkPipelineLayoutCreateInfo layoutInfo{};
    layoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    layoutInfo.setLayoutCount = setLayout != VK_NULL_HANDLE ? 1 : 0;
    layoutInfo.pSetLayouts = &setLayout;
    VK_CHECK(vkCreatePipelineLayout(m_Context.device, &layoutInfo, nullptr, &m_Layout));

    auto shader = std::static_pointer_cast<VulkanShader>(desc.shader);
    VkComputePipelineCreateInfo pipelineInfo{};
    pipelineInfo.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
    pipelineInfo.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    pipelineInfo.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    pipelineInfo.stage.module = shader->GetModule();
    pipelineInfo.stage.pName = shader->GetEntryPoint().c_str();
    pipelineInfo.layout = m_Layout;
    VK_CHECK(vkCreateComputePipelines(m_Context.device, VK_NULL_HANDLE, 1, &pipelineInfo, nullptr, &m_Pipeline));
}

VulkanPipeline::~VulkanPipeline() {
    if (m_Pipeline != VK_NULL_HANDLE) {
        vkDestroyPipeline(m_Context.device, m_Pipeline, nullptr);
    }
    
    if (m_Layout != VK_NULL_HANDLE) {
        vkDestroyPipelineLayout(m_Context.device, m_Layout, nullptr);
    }
}

} // namespace rhi
} // namespace metagfx

