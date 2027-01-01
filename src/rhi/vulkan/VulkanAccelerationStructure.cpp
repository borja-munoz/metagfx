// ============================================================================
// src/rhi/vulkan/VulkanAccelerationStructure.cpp
// ============================================================================
#include "metagfx/core/Logger.h"
#include "metagfx/rhi/vulkan/VulkanAccelerationStructure.h"
#include "metagfx/rhi/vulkan/VulkanBuffer.h"

#include <algorithm>
#include <cstring>

namespace metagfx {
namespace rhi {

namespace {

constexpr uint64 INSTANCE_ALIGNMENT = 16;  // Required by Vulkan

bool Has(AccelerationStructureFlags flags, AccelerationStructureFlags flag) {
    return (flags & flag) != AccelerationStructureFlags::None;
}

uint64 AlignUp(uint64 value, uint64 alignment) {
    return (value + alignment - 1) / alignment * alignment;
}

} // namespace

VulkanAccelerationStructure::VulkanAccelerationStructure(VulkanContext& context, const AccelerationStructureDesc& desc)
    : m_Context(context), m_Desc(desc) {
    for (const AccelerationStructureGeometry& geometry : desc.geometries) {
        for (const auto& buffer : { geometry.vertexBuffer, geometry.indexBuffer }) {
            if (!buffer || (buffer->GetUsage() & BufferUsage::AccelerationStructureInput) == BufferUsage{}) {
                METAGFX_ERROR << "Acceleration structure buffers need BufferUsage::AccelerationStructureInput";
                return;
            }
        }
    }

    std::vector<VkAccelerationStructureGeometryKHR> geometries;
    const VkAccelerationStructureBuildGeometryInfoKHR buildInfo = MakeBuildInfo(geometries, 0);
    std::vector<uint32> primitiveCounts;
    if (desc.level == AccelerationStructureLevel::Top) {
        primitiveCounts.push_back(desc.maxInstanceCount);
    } else {
        for (const auto& geometry : desc.geometries) primitiveCounts.push_back(geometry.indexCount / 3);
    }

    VkAccelerationStructureBuildSizesInfoKHR sizes{};
    sizes.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR;
    m_Context.rayTracing.getBuildSizes(m_Context.device, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &buildInfo,
                                       primitiveCounts.data(), &sizes);
    m_Size = sizes.accelerationStructureSize;
    m_BuildScratchSize = sizes.buildScratchSize;
    m_UpdateScratchSize = sizes.updateScratchSize;

    m_Storage = std::make_unique<VulkanBuffer>(m_Context, m_Size, VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR |
                                               VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, MemoryUsage::GPUOnly);

    VkAccelerationStructureCreateInfoKHR createInfo{};
    createInfo.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR;
    createInfo.buffer = m_Storage->GetHandle();
    createInfo.size = m_Size;
    createInfo.type = buildInfo.type;
    const VkResult result = m_Context.rayTracing.create(m_Context.device, &createInfo, nullptr, &m_Handle);
    if (result != VK_SUCCESS) {
        METAGFX_ERROR << "Failed to create acceleration structure: " << result;
        m_Handle = VK_NULL_HANDLE;
        return;
    }

    VkAccelerationStructureDeviceAddressInfoKHR addressInfo{};
    addressInfo.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR;
    addressInfo.accelerationStructure = m_Handle;
    m_Address = m_Context.rayTracing.getAddress(m_Context.device, &addressInfo);
}

VulkanAccelerationStructure::~VulkanAccelerationStructure() {
    if (m_Handle != VK_NULL_HANDLE) {
        m_Context.rayTracing.destroy(m_Context.device, m_Handle, nullptr);
    }
}

VkAccelerationStructureBuildGeometryInfoKHR VulkanAccelerationStructure::MakeBuildInfo(
    std::vector<VkAccelerationStructureGeometryKHR>& geometries, VkDeviceAddress instances) const {
    if (m_Desc.level == AccelerationStructureLevel::Top) {
        VkAccelerationStructureGeometryKHR geometry{};
        geometry.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR;
        geometry.geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR;
        geometry.geometry.instances.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR;
        geometry.geometry.instances.data.deviceAddress = instances;
        geometries.push_back(geometry);
    } else {
        for (const AccelerationStructureGeometry& source : m_Desc.geometries) {
            VkAccelerationStructureGeometryKHR geometry{};
            geometry.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR;
            geometry.geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR;
            if (source.opaque) geometry.flags = VK_GEOMETRY_OPAQUE_BIT_KHR;
            auto& triangles = geometry.geometry.triangles;
            triangles.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR;
            triangles.vertexFormat = VK_FORMAT_R32G32B32_SFLOAT;
            triangles.vertexData.deviceAddress =
                static_cast<VulkanBuffer*>(source.vertexBuffer.get())->GetDeviceAddress() + source.vertexOffset;
            triangles.vertexStride = source.vertexStride;
            triangles.maxVertex = std::max(source.vertexCount, 1u) - 1;
            triangles.indexType = VK_INDEX_TYPE_UINT32;
            triangles.indexData.deviceAddress =
                static_cast<VulkanBuffer*>(source.indexBuffer.get())->GetDeviceAddress() + source.indexOffset;
            geometries.push_back(geometry);
        }
    }

    VkAccelerationStructureBuildGeometryInfoKHR info{};
    info.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR;
    info.type = m_Desc.level == AccelerationStructureLevel::Top ? VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR
                                                                : VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;
    info.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
    if (Has(m_Desc.flags, AccelerationStructureFlags::PreferFastTrace))
        info.flags |= VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR;
    if (Has(m_Desc.flags, AccelerationStructureFlags::PreferFastBuild))
        info.flags |= VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_BUILD_BIT_KHR;
    if (Has(m_Desc.flags, AccelerationStructureFlags::AllowUpdate))
        info.flags |= VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_UPDATE_BIT_KHR;
    info.geometryCount = static_cast<uint32>(geometries.size());
    info.pGeometries = geometries.data();
    return info;
}

void VulkanAccelerationStructure::Record(VkCommandBuffer commandBuffer,
                                         const std::vector<AccelerationStructureInstance>& instances, bool update,
                                         std::vector<std::shared_ptr<void>>& inUse) {
    if (m_Handle == VK_NULL_HANDLE) return;
    if (update && !Has(m_Desc.flags, AccelerationStructureFlags::AllowUpdate)) {
        METAGFX_ERROR << "Acceleration structure was created without AllowUpdate";
        return;
    }

    VkDeviceAddress instanceAddress = 0;
    std::vector<VkAccelerationStructureBuildRangeInfoKHR> ranges;
    if (m_Desc.level == AccelerationStructureLevel::Top) {
        const uint32 instanceCount = static_cast<uint32>(instances.size());
        if (instanceCount > m_Desc.maxInstanceCount || (update && instanceCount != m_InstanceCount)) {
            METAGFX_ERROR << "Invalid number of instances for an acceleration structure: " << instanceCount;
            return;
        }

        // Earlier frames may still trace what it held before
        inUse.insert(inUse.end(), m_BottomLevels.begin(), m_BottomLevels.end());
        m_BottomLevels.clear();
        m_InstanceCount = instanceCount;

        std::vector<VkAccelerationStructureInstanceKHR> data;
        for (const AccelerationStructureInstance& instance : instances) {
            VkAccelerationStructureInstanceKHR result{};
            for (int row = 0; row < 3; ++row) {
                for (int column = 0; column < 4; ++column) {
                    result.transform.matrix[row][column] = instance.transform[column][row];
                }
            }
            result.instanceCustomIndex = instance.customIndex & 0xFFFFFFu;
            result.mask = instance.mask;
            if (instance.bottomLevel) {
                result.accelerationStructureReference =
                    static_cast<VulkanAccelerationStructure*>(instance.bottomLevel.get())->m_Address;
                if (std::find(m_BottomLevels.begin(), m_BottomLevels.end(), instance.bottomLevel) == m_BottomLevels.end()) {
                    m_BottomLevels.push_back(instance.bottomLevel);
                }
            }
            data.push_back(result);
        }

        const uint64 size = data.size() * sizeof(data[0]);
        const auto buffer = CreateRef<VulkanBuffer>(m_Context, size + INSTANCE_ALIGNMENT,
                                                    VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR |
                                                    VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, MemoryUsage::CPUToGPU);
        instanceAddress = AlignUp(buffer->GetDeviceAddress(), INSTANCE_ALIGNMENT);
        if (size > 0) buffer->CopyData(data.data(), size, instanceAddress - buffer->GetDeviceAddress());
        inUse.push_back(buffer);
        ranges.push_back({ instanceCount, 0, 0, 0 });
    } else {
        for (const auto& geometry : m_Desc.geometries) ranges.push_back({ geometry.indexCount / 3, 0, 0, 0 });
    }

    const uint64 alignment = m_Context.rayTracing.scratchAlignment;
    const uint64 scratchSize = std::max<uint64>(update ? m_UpdateScratchSize : m_BuildScratchSize, 1);
    const auto scratch = CreateRef<VulkanBuffer>(m_Context, scratchSize + alignment, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
                                                 VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, MemoryUsage::GPUOnly);
    inUse.push_back(scratch);

    std::vector<VkAccelerationStructureGeometryKHR> geometries;
    VkAccelerationStructureBuildGeometryInfoKHR info = MakeBuildInfo(geometries, instanceAddress);
    info.mode = update ? VK_BUILD_ACCELERATION_STRUCTURE_MODE_UPDATE_KHR : VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
    info.srcAccelerationStructure = update ? m_Handle : VK_NULL_HANDLE;
    info.dstAccelerationStructure = m_Handle;
    info.scratchData.deviceAddress = AlignUp(scratch->GetDeviceAddress(), alignment);

    // Wait for commands that write the triangles, or still trace what is replaced
    VkMemoryBarrier barrier{};
    barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
    barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_SHADER_WRITE_BIT |
                            VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
    barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR |
                            VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
    vkCmdPipelineBarrier(commandBuffer,
                         VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT |
                         VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR,
                         VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR, 0, 1, &barrier, 0, nullptr, 0, nullptr);

    const VkAccelerationStructureBuildRangeInfoKHR* rangePointer = ranges.data();
    m_Context.rayTracing.cmdBuild(commandBuffer, 1, &info, &rangePointer);

    // Callers need no barriers: what follows may build the top level from it, or trace it
    barrier.srcAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
    barrier.dstAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR;
    vkCmdPipelineBarrier(commandBuffer, VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR,
                         VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT |
                         VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 1, &barrier, 0, nullptr, 0, nullptr);
}

} // namespace rhi
} // namespace metagfx
