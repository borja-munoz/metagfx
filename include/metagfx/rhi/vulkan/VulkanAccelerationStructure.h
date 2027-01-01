// ============================================================================
// include/metagfx/rhi/vulkan/VulkanAccelerationStructure.h
// ============================================================================
#pragma once

#include "metagfx/rhi/AccelerationStructure.h"
#include "VulkanTypes.h"

#include <memory>
#include <vector>

namespace metagfx {
namespace rhi {

class VulkanBuffer;

class VulkanAccelerationStructure : public AccelerationStructure {
public:
    VulkanAccelerationStructure(VulkanContext& context, const AccelerationStructureDesc& desc);
    ~VulkanAccelerationStructure() override;

    AccelerationStructureLevel GetLevel() const override { return m_Desc.level; }
    uint64 GetSize() const override { return m_Size; }

    // Vulkan-specific
    VkAccelerationStructureKHR GetHandle() const { return m_Handle; }  // Null if creation failed

    // Builds it, or updates it in place. What the GPU needs until it has finished is added to inUse.
    void Record(VkCommandBuffer commandBuffer, const std::vector<AccelerationStructureInstance>& instances, bool update,
                std::vector<std::shared_ptr<void>>& inUse);

private:
    // The result points into geometries
    VkAccelerationStructureBuildGeometryInfoKHR MakeBuildInfo(std::vector<VkAccelerationStructureGeometryKHR>& geometries,
                                                              VkDeviceAddress instances) const;

    VulkanContext& m_Context;
    AccelerationStructureDesc m_Desc;  // Keeps the triangles alive
    VkAccelerationStructureKHR m_Handle = VK_NULL_HANDLE;
    std::unique_ptr<VulkanBuffer> m_Storage;
    VkDeviceAddress m_Address = 0;
    uint64 m_Size = 0;
    uint64 m_BuildScratchSize = 0;
    uint64 m_UpdateScratchSize = 0;

    // Top level: what it was last built from
    std::vector<Ref<AccelerationStructure>> m_BottomLevels;
    uint32 m_InstanceCount = 0;
};

} // namespace rhi
} // namespace metagfx
