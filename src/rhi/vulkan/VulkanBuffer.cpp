// ============================================================================
// src/rhi/vulkan/VulkanBuffer.cpp
// ============================================================================
#include "metagfx/core/Logger.h"
#include "metagfx/rhi/vulkan/VulkanBuffer.h"
#include "metagfx/rhi/vulkan/VulkanDevice.h"

#include <cstring>

namespace metagfx {
namespace rhi {

VulkanBuffer::VulkanBuffer(VulkanContext& context, const BufferDesc& desc)
    : m_Context(context), m_Size(desc.size), m_Usage(desc.usage), m_MemoryUsage(desc.memoryUsage) {
    VkBufferUsageFlags usage = ToVulkanBufferUsage(desc.usage);
    if (context.rayTracing.available && (desc.usage & BufferUsage::AccelerationStructureInput) != BufferUsage{}) {
        usage |= VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR |
                 VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
    }
    Create(usage);
}

VulkanBuffer::VulkanBuffer(VulkanContext& context, uint64 size, VkBufferUsageFlags usage, MemoryUsage memoryUsage)
    : m_Context(context), m_Size(size), m_MemoryUsage(memoryUsage) {
    Create(usage);
}

void VulkanBuffer::Create(VkBufferUsageFlags usage) {
    VkBufferCreateInfo bufferInfo{};
    bufferInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bufferInfo.size = m_Size;
    bufferInfo.usage = usage;
    bufferInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    
    VK_CHECK(vkCreateBuffer(m_Context.device, &bufferInfo, nullptr, &m_Buffer));
    
    VkMemoryRequirements memRequirements;
    vkGetBufferMemoryRequirements(m_Context.device, m_Buffer, &memRequirements);
    
    VkMemoryAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    allocInfo.allocationSize = memRequirements.size;
    
    VkMemoryAllocateFlagsInfo flagsInfo{};
    flagsInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO;
    flagsInfo.flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT;
    if (usage & VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT) allocInfo.pNext = &flagsInfo;

    // Find memory type
    VkMemoryPropertyFlags properties = ToVulkanMemoryUsage(m_MemoryUsage);
    allocInfo.memoryTypeIndex = 0;
    for (uint32 i = 0; i < m_Context.memoryProperties.memoryTypeCount; i++) {
        if ((memRequirements.memoryTypeBits & (1 << i)) &&
            (m_Context.memoryProperties.memoryTypes[i].propertyFlags & properties) == properties) {
            allocInfo.memoryTypeIndex = i;
            break;
        }
    }
    
    VK_CHECK(vkAllocateMemory(m_Context.device, &allocInfo, nullptr, &m_Memory));
    VK_CHECK(vkBindBufferMemory(m_Context.device, m_Buffer, m_Memory, 0));
}

VulkanBuffer::~VulkanBuffer() {
    if (m_MappedData != nullptr) {
        Unmap();
    }
    
    if (m_Buffer != VK_NULL_HANDLE) {
        vkDestroyBuffer(m_Context.device, m_Buffer, nullptr);
    }
    
    if (m_Memory != VK_NULL_HANDLE) {
        vkFreeMemory(m_Context.device, m_Memory, nullptr);
    }
}

VkDeviceAddress VulkanBuffer::GetDeviceAddress() const {
    VkBufferDeviceAddressInfo info{};
    info.sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO;
    info.buffer = m_Buffer;
    return vkGetBufferDeviceAddress(m_Context.device, &info);
}

void* VulkanBuffer::Map() {
    if (m_MappedData == nullptr) {
        VK_CHECK(vkMapMemory(m_Context.device, m_Memory, 0, m_Size, 0, &m_MappedData));
    }
    return m_MappedData;
}

void VulkanBuffer::Unmap() {
    if (m_MappedData != nullptr) {
        vkUnmapMemory(m_Context.device, m_Memory);
        m_MappedData = nullptr;
    }
}

void VulkanBuffer::CopyData(const void* data, uint64 size, uint64 offset) {
    void* mapped = Map();
    memcpy(static_cast<char*>(mapped) + offset, data, size);

    // No flush: ToVulkanMemoryUsage only gives the CPU coherent memory

    // NOTE: Keep buffer persistently mapped (like Metal does)
    // Only unmap in destructor
    // Unmap();
}

} // namespace rhi
} // namespace metagfx

