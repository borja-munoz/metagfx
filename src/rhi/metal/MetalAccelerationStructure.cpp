// ============================================================================
// src/rhi/metal/MetalAccelerationStructure.cpp
// ============================================================================
#include "metagfx/core/Logger.h"
#include "metagfx/rhi/metal/MetalAccelerationStructure.h"
#include "metagfx/rhi/metal/MetalBuffer.h"

#include <algorithm>
#include <unordered_map>

namespace metagfx {
namespace rhi {

namespace {

using InstanceDescriptor = MTL::AccelerationStructureUserIDInstanceDescriptor;

bool Has(AccelerationStructureFlags flags, AccelerationStructureFlags flag) {
    return (flags & flag) != AccelerationStructureFlags::None;
}

} // namespace

MetalAccelerationStructure::MetalAccelerationStructure(MetalContext& context, const AccelerationStructureDesc& desc)
    : m_Context(context), m_Desc(desc) {
    for (const AccelerationStructureGeometry& geometry : desc.geometries) {
        for (const auto& buffer : { geometry.vertexBuffer, geometry.indexBuffer }) {
            // Metal does not need it, but other backends will
            if (!buffer || (buffer->GetUsage() & BufferUsage::AccelerationStructureInput) == BufferUsage{}) {
                MTL_LOG_ERROR("Acceleration structure buffers need BufferUsage::AccelerationStructureInput");
                return;
            }
        }
    }

    const MTL::AccelerationStructureSizes sizes =
        m_Context.device->accelerationStructureSizes(MakeDescriptor(desc.maxInstanceCount, nullptr));
    m_ScratchSize = std::max({ sizes.buildScratchBufferSize, sizes.refitScratchBufferSize, NS::UInteger(16) });
    m_Handle = m_Context.device->newAccelerationStructure(sizes.accelerationStructureSize);
    if (!m_Handle) {
        MTL_LOG_ERROR("Failed to create acceleration structure");
        return;
    }
    if (desc.debugName) {
        m_Handle->setLabel(NS::String::string(desc.debugName, NS::UTF8StringEncoding));
    }
}

MetalAccelerationStructure::~MetalAccelerationStructure() {
    if (m_Handle) m_Handle->release();
}

MTL::AccelerationStructureDescriptor* MetalAccelerationStructure::MakeDescriptor(uint32 instanceCount,
                                                                                 MTL::Buffer* instanceBuffer) const {
    MTL::AccelerationStructureDescriptor* result;
    if (m_Desc.level == AccelerationStructureLevel::Bottom) {
        std::vector<NS::Object*> geometries;
        for (const AccelerationStructureGeometry& geometry : m_Desc.geometries) {
            auto* triangles = MTL::AccelerationStructureTriangleGeometryDescriptor::descriptor();
            triangles->setVertexBuffer(static_cast<MetalBuffer*>(geometry.vertexBuffer.get())->GetHandle());
            triangles->setVertexBufferOffset(geometry.vertexOffset);
            triangles->setVertexStride(geometry.vertexStride);
            triangles->setVertexFormat(MTL::AttributeFormatFloat3);
            triangles->setIndexBuffer(static_cast<MetalBuffer*>(geometry.indexBuffer.get())->GetHandle());
            triangles->setIndexBufferOffset(geometry.indexOffset);
            triangles->setIndexType(MTL::IndexTypeUInt32);
            triangles->setTriangleCount(geometry.indexCount / 3);
            triangles->setOpaque(geometry.opaque);
            geometries.push_back(triangles);
        }
        auto* descriptor = MTL::PrimitiveAccelerationStructureDescriptor::descriptor();
        descriptor->setGeometryDescriptors(NS::Array::array(geometries.data(), geometries.size()));
        result = descriptor;
    } else {
        std::vector<NS::Object*> bottomLevels;
        for (const auto& structure : m_BottomLevels) {
            bottomLevels.push_back(static_cast<MetalAccelerationStructure*>(structure.get())->GetHandle());
        }
        auto* descriptor = MTL::InstanceAccelerationStructureDescriptor::descriptor();
        descriptor->setInstanceDescriptorType(MTL::AccelerationStructureInstanceDescriptorTypeUserID);
        descriptor->setInstanceDescriptorStride(sizeof(InstanceDescriptor));
        descriptor->setInstanceCount(instanceCount);
        if (instanceBuffer) {
            descriptor->setInstanceDescriptorBuffer(instanceBuffer);
            descriptor->setInstancedAccelerationStructures(NS::Array::array(bottomLevels.data(), bottomLevels.size()));
        }
        result = descriptor;
    }

    // Tracing fast is what Metal does by default
    MTL::AccelerationStructureUsage usage = MTL::AccelerationStructureUsageNone;
    if (Has(m_Desc.flags, AccelerationStructureFlags::AllowUpdate)) usage |= MTL::AccelerationStructureUsageRefit;
    if (Has(m_Desc.flags, AccelerationStructureFlags::PreferFastBuild)) {
        usage |= MTL::AccelerationStructureUsagePreferFastBuild;
    }
    result->setUsage(usage);
    return result;
}

void MetalAccelerationStructure::Encode(MTL::AccelerationStructureCommandEncoder* encoder,
                                        const std::vector<AccelerationStructureInstance>& instances, bool update) {
    if (!m_Handle) return;
    if (update && !Has(m_Desc.flags, AccelerationStructureFlags::AllowUpdate)) {
        MTL_LOG_ERROR("Acceleration structure was created without AllowUpdate");
        return;
    }

    // The command buffer keeps both buffers alive until it has finished, so builds in flight do not share them
    MTL::Buffer* instanceBuffer = nullptr;
    const uint32 instanceCount = static_cast<uint32>(instances.size());
    if (m_Desc.level == AccelerationStructureLevel::Top) {
        if (instanceCount > m_Desc.maxInstanceCount || (update && instanceCount != m_InstanceCount)) {
            MTL_LOG_ERROR("Invalid number of instances for an acceleration structure: " << instanceCount);
            return;
        }
        m_InstanceCount = instanceCount;
        m_BottomLevels.clear();
        std::unordered_map<AccelerationStructure*, uint32> indices;

        instanceBuffer = m_Context.device->newBuffer(std::max<size_t>(instanceCount, 1) * sizeof(InstanceDescriptor),
                                                     MTL::ResourceStorageModeShared);
        auto* descriptors = static_cast<InstanceDescriptor*>(instanceBuffer->contents());
        for (const AccelerationStructureInstance& instance : instances) {
            const auto [index, isNew] = indices.try_emplace(instance.bottomLevel.get(),
                                                            static_cast<uint32>(m_BottomLevels.size()));
            if (isNew) m_BottomLevels.push_back(instance.bottomLevel);

            InstanceDescriptor& descriptor = *descriptors++;
            for (int column = 0; column < 4; ++column) {
                for (int row = 0; row < 3; ++row) {
                    descriptor.transformationMatrix.columns[column][row] = instance.transform[column][row];
                }
            }
            // With the default winding, front faces are those of AccelerationStructureGeometry
            descriptor.options = MTL::AccelerationStructureInstanceOptionNone;
            descriptor.mask = instance.mask;
            descriptor.intersectionFunctionTableOffset = 0;
            descriptor.accelerationStructureIndex = index->second;
            descriptor.userID = instance.customIndex;
        }
    }

    MTL::Buffer* scratch = m_Context.device->newBuffer(m_ScratchSize, MTL::ResourceStorageModePrivate);
    const MTL::AccelerationStructureDescriptor* descriptor = MakeDescriptor(instanceCount, instanceBuffer);
    if (update) {
        encoder->refitAccelerationStructure(m_Handle, descriptor, nullptr, scratch, 0);  // In place
    } else {
        encoder->buildAccelerationStructure(m_Handle, descriptor, scratch, 0);
    }
    scratch->release();
    if (instanceBuffer) instanceBuffer->release();
}

void MetalAccelerationStructure::Bind(MTL::ComputeCommandEncoder* encoder, uint32 index) const {
    encoder->setAccelerationStructure(m_Handle, index);
    for (const auto& structure : m_BottomLevels) {
        encoder->useResource(static_cast<MetalAccelerationStructure*>(structure.get())->GetHandle(),
                             MTL::ResourceUsageRead);
    }
}

void MetalAccelerationStructure::Bind(MTL::RenderCommandEncoder* encoder, uint32 index) const {
    encoder->setFragmentAccelerationStructure(m_Handle, index);
    for (const auto& structure : m_BottomLevels) {
        encoder->useResource(static_cast<MetalAccelerationStructure*>(structure.get())->GetHandle(),
                             MTL::ResourceUsageRead, MTL::RenderStageFragment);
    }
}

} // namespace rhi
} // namespace metagfx
