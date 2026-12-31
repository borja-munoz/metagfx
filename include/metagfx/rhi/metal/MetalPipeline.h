// ============================================================================
// include/metagfx/rhi/metal/MetalPipeline.h
// ============================================================================
#pragma once

#include "metagfx/rhi/Pipeline.h"
#include "MetalTypes.h"

namespace metagfx {
namespace rhi {

class MetalPipeline : public Pipeline {
public:
    MetalPipeline(MetalContext& context, const PipelineDesc& desc);
    ~MetalPipeline() override;

    // Metal-specific
    MTL::RenderPipelineState* GetRenderPipelineState() const { return m_RenderPipelineState; }
    MTL::DepthStencilState* GetDepthStencilState() const { return m_DepthStencilState; }

    MTL::PrimitiveType GetPrimitiveType() const { return m_PrimitiveType; }
    MTL::CullMode GetCullMode() const { return m_CullMode; }
    MTL::Winding GetFrontFace() const { return m_FrontFace; }
    MTL::TriangleFillMode GetFillMode() const { return m_FillMode; }

private:
    MetalContext& m_Context;
    MTL::RenderPipelineState* m_RenderPipelineState = nullptr;
    MTL::DepthStencilState* m_DepthStencilState = nullptr;

    MTL::PrimitiveType m_PrimitiveType = MTL::PrimitiveTypeTriangle;
    MTL::CullMode m_CullMode = MTL::CullModeBack;
    MTL::Winding m_FrontFace = MTL::WindingCounterClockwise;
    MTL::TriangleFillMode m_FillMode = MTL::TriangleFillModeFill;
};

class MetalComputePipeline : public Pipeline {
public:
    MetalComputePipeline(MetalContext& context, const ComputePipelineDesc& desc);
    ~MetalComputePipeline() override;

    bool IsCompute() const override { return true; }

    // Metal-specific
    MTL::ComputePipelineState* GetState() const { return m_State; }
    MTL::Size GetWorkgroupSize() const { return m_WorkgroupSize; }

private:
    MTL::ComputePipelineState* m_State = nullptr;
    MTL::Size m_WorkgroupSize{ 1, 1, 1 };
};

} // namespace rhi
} // namespace metagfx
