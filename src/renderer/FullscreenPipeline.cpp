// ============================================================================
// src/renderer/FullscreenPipeline.cpp
// ============================================================================
#include "FullscreenPipeline.h"

#include "metagfx/rhi/GraphicsDevice.h"
#include "metagfx/rhi/Pipeline.h"
#include "metagfx/rhi/Shader.h"

namespace metagfx {

using namespace rhi;

namespace {

const std::vector<uint8> VERTEX_SHADER = {
#include "trace_view.vert.spv.inl"
};

} // namespace

Ref<Pipeline> CreateFullscreenPipeline(GraphicsDevice& device, const std::vector<uint8>& fragmentCode,
                                       const Ref<DescriptorSet>& layout) {
    const auto createShader = [&device](ShaderStage stage, const std::vector<uint8>& code) {
        ShaderDesc desc{};
        desc.stage = stage;
        desc.code = code;
        desc.entryPoint = "main";
        return device.CreateShader(desc);
    };
    PipelineDesc desc{};
    desc.vertexShader = createShader(ShaderStage::Vertex, VERTEX_SHADER);
    desc.fragmentShader = createShader(ShaderStage::Fragment, fragmentCode);
    desc.rasterization.cullMode = CullMode::None;
    // Changes nothing, but tells the backends that there is a depth buffer
    desc.depthStencil.depthTestEnable = true;
    desc.depthStencil.depthWriteEnable = false;
    desc.depthStencil.depthCompareOp = CompareOp::Always;
    desc.colorAttachments = { ColorAttachmentState{} };
    desc.descriptorSetLayout = layout;
    device.SetActiveDescriptorSetLayout(layout);
    return device.CreateGraphicsPipeline(desc);
}

} // namespace metagfx
