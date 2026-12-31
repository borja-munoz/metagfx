// ============================================================================
// include/metagfx/rhi/metal/MetalAccelerationStructure.h
// ============================================================================
#pragma once

#include "metagfx/rhi/AccelerationStructure.h"
#include "MetalTypes.h"

namespace metagfx {
namespace rhi {

class MetalAccelerationStructure : public AccelerationStructure {
public:
    MetalAccelerationStructure(MetalContext& context, const AccelerationStructureDesc& desc);
    ~MetalAccelerationStructure() override;

    AccelerationStructureLevel GetLevel() const override { return m_Desc.level; }
    uint64 GetSize() const override { return m_Handle ? m_Handle->size() : 0; }

    // Metal-specific
    MTL::AccelerationStructure* GetHandle() const { return m_Handle; }  // Null if it could not be created

    // Records a build, or an update of what was built before
    void Encode(MTL::AccelerationStructureCommandEncoder* encoder,
                const std::vector<AccelerationStructureInstance>& instances, bool update);

    // Binds it to a compute or fragment shader, together with the bottom level it refers to
    void Bind(MTL::ComputeCommandEncoder* encoder, uint32 index) const;
    void Bind(MTL::RenderCommandEncoder* encoder, uint32 index) const;

private:
    // Autoreleased. instanceBuffer is only needed to build a top level.
    MTL::AccelerationStructureDescriptor* MakeDescriptor(uint32 instanceCount, MTL::Buffer* instanceBuffer) const;

    MetalContext& m_Context;
    AccelerationStructureDesc m_Desc;
    MTL::AccelerationStructure* m_Handle = nullptr;
    uint64 m_ScratchSize = 0;

    // Of the last build. Without repetitions, although many instances may share one.
    std::vector<Ref<AccelerationStructure>> m_BottomLevels;
    uint32 m_InstanceCount = 0;
};

} // namespace rhi
} // namespace metagfx
