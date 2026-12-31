// ============================================================================
// src/rhi/webgpu/WebGPUPipeline.cpp
// ============================================================================
#include "metagfx/rhi/webgpu/WebGPUPipeline.h"
#include "metagfx/rhi/webgpu/WebGPUShader.h"
#include "metagfx/rhi/webgpu/WebGPUDescriptorSet.h"
#include "metagfx/core/Logger.h"
#include <algorithm>
#include <map>
#include <stdexcept>

namespace metagfx {
namespace rhi {

// Null (automatic layout) without a descriptor set
static wgpu::PipelineLayout CreatePipelineLayout(WebGPUContext& context, const Ref<DescriptorSet>& descriptorSet) {
    if (!descriptorSet) return nullptr;
    wgpu::BindGroupLayout bindGroupLayout =
        std::static_pointer_cast<WebGPUDescriptorSet>(descriptorSet)->GetBindGroupLayout();

    wgpu::PipelineLayoutDescriptor layoutDesc{};
    layoutDesc.label = "Pipeline Layout";
    layoutDesc.bindGroupLayoutCount = 1;
    layoutDesc.bindGroupLayouts = &bindGroupLayout;
    return context.device.CreatePipelineLayout(&layoutDesc);
}

WebGPUPipeline::WebGPUPipeline(WebGPUContext& context, const PipelineDesc& desc)
    : m_Context(context) {

    // Store rasterization state
    m_PrimitiveTopology = ToWebGPUPrimitiveTopology(desc.topology);
    m_CullMode = ToWebGPUCullMode(desc.rasterization.cullMode);
    m_FrontFace = ToWebGPUFrontFace(desc.rasterization.frontFace);

    // Create pipeline layout from descriptor set layout (if provided)
    wgpu::PipelineLayout pipelineLayout = CreatePipelineLayout(m_Context, desc.descriptorSetLayout);

    // Create render pipeline descriptor
    wgpu::RenderPipelineDescriptor pipelineDesc{};
    pipelineDesc.label = "Render Pipeline";
    pipelineDesc.layout = pipelineLayout;  // Use explicit layout or nullptr for automatic

    // Vertex state
    wgpu::VertexState vertexState{};
    if (desc.vertexShader) {
        auto webgpuShader = static_cast<WebGPUShader*>(desc.vertexShader.get());
        vertexState.module = webgpuShader->GetModule();
        vertexState.entryPoint = webgpuShader->GetEntryPoint().c_str();
    }

    // Vertex buffer layouts
    std::vector<wgpu::VertexBufferLayout> vertexBuffers;
    std::vector<std::vector<wgpu::VertexAttribute>> vertexAttributesStorage;

    const auto& attributes = !desc.vertexInputState.attributes.empty()
        ? desc.vertexInputState.attributes
        : desc.vertexInput.attributes;
    const auto& bindings = desc.vertexInputState.bindings;

    if (!attributes.empty()) {
        // Group attributes by binding
        std::map<uint32, std::vector<VertexAttribute>> attributesByBinding;
        for (const auto& attr : attributes) {
            attributesByBinding[attr.binding].push_back(attr);
        }

        // Create vertex buffer layouts
        for (const auto& [binding, attrs] : attributesByBinding) {
            // Find stride from bindings or use vertexInput.stride
            uint32 stride = desc.vertexInput.stride;
            VertexInputRate inputRate = VertexInputRate::Vertex;

            if (!bindings.empty()) {
                auto bindingIt = std::find_if(bindings.begin(), bindings.end(),
                    [binding](const VertexInputBinding& b) { return b.binding == binding; });
                if (bindingIt != bindings.end()) {
                    stride = bindingIt->stride;
                    inputRate = bindingIt->inputRate;
                }
            }

            // Create WebGPU vertex attributes
            std::vector<wgpu::VertexAttribute> wgpuAttrs;
            for (const auto& attr : attrs) {
                wgpu::VertexAttribute wgpuAttr{};
                wgpuAttr.format = ToWebGPUVertexFormat(attr.format);
                wgpuAttr.offset = attr.offset;
                wgpuAttr.shaderLocation = attr.location;
                wgpuAttrs.push_back(wgpuAttr);
            }

            vertexAttributesStorage.push_back(std::move(wgpuAttrs));

            wgpu::VertexBufferLayout bufferLayout{};
            bufferLayout.arrayStride = stride;
            bufferLayout.stepMode = (inputRate == VertexInputRate::Vertex)
                ? wgpu::VertexStepMode::Vertex
                : wgpu::VertexStepMode::Instance;
            bufferLayout.attributeCount = vertexAttributesStorage.back().size();
            bufferLayout.attributes = vertexAttributesStorage.back().data();

            vertexBuffers.push_back(bufferLayout);
        }

        vertexState.bufferCount = vertexBuffers.size();
        vertexState.buffers = vertexBuffers.data();
    }

    pipelineDesc.vertex = vertexState;

    // Primitive state
    wgpu::PrimitiveState primitiveState{};
    primitiveState.topology = m_PrimitiveTopology;
    primitiveState.stripIndexFormat = wgpu::IndexFormat::Undefined;
    primitiveState.frontFace = m_FrontFace;
    primitiveState.cullMode = m_CullMode;

    pipelineDesc.primitive = primitiveState;

    // Depth/stencil state
    wgpu::DepthStencilState depthStencilState{};
    if (desc.depthStencil.depthTestEnable || desc.depthStencil.depthWriteEnable) {
        depthStencilState.format = wgpu::TextureFormat::Depth32Float;
        depthStencilState.depthWriteEnabled = desc.depthStencil.depthWriteEnable;
        depthStencilState.depthCompare = ToWebGPUCompareFunction(desc.depthStencil.depthCompareOp);

        pipelineDesc.depthStencil = &depthStencilState;
    }

    // Multisample state
    wgpu::MultisampleState multisampleState{};
    multisampleState.count = 1;
    multisampleState.mask = 0xFFFFFFFF;
    multisampleState.alphaToCoverageEnabled = false;

    pipelineDesc.multisample = multisampleState;

    // Fragment state
    wgpu::FragmentState fragmentState{};
    wgpu::ColorTargetState colorTarget{};
    wgpu::BlendState blendState{};

    if (desc.fragmentShader) {
        auto webgpuShader = static_cast<WebGPUShader*>(desc.fragmentShader.get());
        fragmentState.module = webgpuShader->GetModule();
        fragmentState.entryPoint = webgpuShader->GetEntryPoint().c_str();

        // Determine if this is a depth-only pass (no color outputs)
        // Depth-only passes have depth enabled but no color attachments
        bool isDepthOnly = desc.depthOnly ||
                          (desc.colorAttachments.empty() &&
                           (desc.depthStencil.depthTestEnable || desc.depthStencil.depthWriteEnable));

        // Color targets
        if (isDepthOnly) {
            // Depth-only rendering (e.g., shadow maps) - no color targets
            fragmentState.targetCount = 0;
            fragmentState.targets = nullptr;
        } else if (desc.colorAttachments.empty()) {
            // Default: one color attachment with BGRA8
            colorTarget.format = wgpu::TextureFormat::BGRA8Unorm;
            colorTarget.writeMask = desc.colorWriteEnable ? wgpu::ColorWriteMask::All : wgpu::ColorWriteMask::None;

            fragmentState.targetCount = 1;
            fragmentState.targets = &colorTarget;
        } else {
            // Use specified color attachments
            // For simplicity, use first attachment's settings
            colorTarget.format = wgpu::TextureFormat::BGRA8Unorm;
            colorTarget.writeMask = desc.colorWriteEnable ? wgpu::ColorWriteMask::All : wgpu::ColorWriteMask::None;

            if (desc.colorAttachments[0].blendEnable) {
                // Default alpha blending
                blendState.color.operation = wgpu::BlendOperation::Add;
                blendState.color.srcFactor = wgpu::BlendFactor::SrcAlpha;
                blendState.color.dstFactor = wgpu::BlendFactor::OneMinusSrcAlpha;
                blendState.alpha.operation = wgpu::BlendOperation::Add;
                blendState.alpha.srcFactor = wgpu::BlendFactor::One;
                blendState.alpha.dstFactor = wgpu::BlendFactor::Zero;

                colorTarget.blend = &blendState;
            }

            fragmentState.targetCount = 1;
            fragmentState.targets = &colorTarget;
        }

        pipelineDesc.fragment = &fragmentState;
    }

    // Create render pipeline
    m_RenderPipeline = m_Context.device.CreateRenderPipeline(&pipelineDesc);

    if (!m_RenderPipeline) {
        METAGFX_ERROR << "Failed to create render pipeline";
        throw std::runtime_error("Failed to create WebGPU render pipeline");
    }

    METAGFX_INFO << "WebGPU render pipeline created successfully";
}

WebGPUPipeline::~WebGPUPipeline() {
    m_RenderPipeline = nullptr;
}

WebGPUComputePipeline::WebGPUComputePipeline(WebGPUContext& context, const ComputePipelineDesc& desc) {
    auto shader = static_cast<WebGPUShader*>(desc.shader.get());

    wgpu::ComputePipelineDescriptor pipelineDesc{};
    pipelineDesc.label = desc.debugName ? desc.debugName : "Compute Pipeline";
    pipelineDesc.layout = CreatePipelineLayout(context, desc.descriptorSetLayout);
    pipelineDesc.compute.module = shader->GetModule();
    pipelineDesc.compute.entryPoint = shader->GetEntryPoint().c_str();

    m_ComputePipeline = context.device.CreateComputePipeline(&pipelineDesc);
    if (!m_ComputePipeline) {
        METAGFX_ERROR << "Failed to create compute pipeline";
        throw std::runtime_error("Failed to create WebGPU compute pipeline");
    }
}

} // namespace rhi
} // namespace metagfx
