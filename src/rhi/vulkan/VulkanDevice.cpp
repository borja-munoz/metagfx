// ============================================================================
// src/rhi/vulkan/VulkanDevice.cpp
// ============================================================================
#include "metagfx/core/Logger.h"
#include "metagfx/rhi/vulkan/VulkanDevice.h"
#include "metagfx/rhi/vulkan/VulkanSwapChain.h"
#include "metagfx/rhi/vulkan/VulkanBuffer.h"
#include "metagfx/rhi/vulkan/VulkanTexture.h"
#include "metagfx/rhi/vulkan/VulkanSampler.h"
#include "metagfx/rhi/vulkan/VulkanShader.h"
#include "metagfx/rhi/vulkan/VulkanPipeline.h"
#include "metagfx/rhi/vulkan/VulkanCommandBuffer.h"
#include "metagfx/rhi/vulkan/VulkanFramebuffer.h"
#include "metagfx/rhi/vulkan/VulkanDescriptorSet.h"
#include "metagfx/rhi/vulkan/VulkanAccelerationStructure.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <type_traits>

namespace metagfx {
namespace rhi {

VulkanDevice::VulkanDevice(SDL_Window* window) : m_Window(window) {
    METAGFX_INFO << "Initializing Vulkan device...";

    CreateInstance(window);
    PickPhysicalDevice();
    CreateLogicalDevice();
    CreateCommandPool();
    
    // Create swap chain
    if (window) {
        m_SwapChain = CreateRef<VulkanSwapChain>(m_Context, window);
    }
    
    // Fill device info
    m_DeviceInfo.deviceName = std::string(m_Context.deviceProperties.deviceName);
    m_DeviceInfo.api = GraphicsAPI::Vulkan;
    m_DeviceInfo.apiVersion = m_Context.deviceProperties.apiVersion;
    m_DeviceInfo.rayTracing = m_Context.rayTracing.available ? RayTracingSupport::Hardware : RayTracingSupport::Compute;
    m_DeviceInfo.maxStorageBufferSize = m_Context.deviceProperties.limits.maxStorageBufferRange;
    m_DeviceInfo.maxTextureSize = m_Context.deviceProperties.limits.maxImageDimension2D;

    METAGFX_INFO << "Vulkan device initialized: " << m_DeviceInfo.deviceName;
    METAGFX_INFO << "Ray tracing: " << (m_Context.rayTracing.available ? "hardware" : "compute shaders");
}

VulkanDevice::~VulkanDevice() {
    WaitIdle();

    m_SubmittedCommandBuffers.clear();
    m_DescriptorSetLayout.reset();
    m_SwapChain.reset();
    
    if (m_CommandPool != VK_NULL_HANDLE) {
        vkDestroyCommandPool(m_Context.device, m_CommandPool, nullptr);
    }
    
    if (m_Context.device != VK_NULL_HANDLE) {
        vkDestroyDevice(m_Context.device, nullptr);
    }
    
    if (m_Context.surface != VK_NULL_HANDLE) {
        vkDestroySurfaceKHR(m_Context.instance, m_Context.surface, nullptr);
    }
    
    if (m_DebugMessenger != VK_NULL_HANDLE) {
        const auto destroyMessenger = reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(
            vkGetInstanceProcAddr(m_Context.instance, "vkDestroyDebugUtilsMessengerEXT"));
        destroyMessenger(m_Context.instance, m_DebugMessenger, nullptr);
    }

    if (m_Context.instance != VK_NULL_HANDLE) {
        vkDestroyInstance(m_Context.instance, nullptr);
    }
    
    METAGFX_INFO << "Vulkan device destroyed";
}

namespace {

constexpr const char* VALIDATION_LAYER = "VK_LAYER_KHRONOS_validation";

bool IsValidationRequested() {
    const char* value = std::getenv("METAGFX_VALIDATION");
    return value && std::strcmp(value, "1") == 0;
}

bool HasValidationLayer() {
    uint32 count = 0;
    vkEnumerateInstanceLayerProperties(&count, nullptr);
    std::vector<VkLayerProperties> layers(count);
    vkEnumerateInstanceLayerProperties(&count, layers.data());
    return std::any_of(layers.begin(), layers.end(), [](const VkLayerProperties& layer) {
        return std::strcmp(layer.layerName, VALIDATION_LAYER) == 0;
    });
}

VKAPI_ATTR VkBool32 VKAPI_CALL OnValidationMessage(VkDebugUtilsMessageSeverityFlagBitsEXT,
                                                   VkDebugUtilsMessageTypeFlagsEXT,
                                                   const VkDebugUtilsMessengerCallbackDataEXT* data, void* userData) {
    ++*static_cast<std::atomic<uint32>*>(userData);
    METAGFX_ERROR << "Vulkan validation: " << data->pMessage;
    return VK_FALSE;
}

} // namespace

void VulkanDevice::CreateInstance(SDL_Window* window) {
    // Get required extensions from SDL
    uint32_t sdlExtensionCount = 0;
    char const* const* sdlExtensions = window ? SDL_Vulkan_GetInstanceExtensions(&sdlExtensionCount) : nullptr;
    
    if (window && !sdlExtensions) {
        METAGFX_ERROR << "Failed to get Vulkan instance extensions from SDL: " << SDL_GetError();
        return;
    }
    
    std::vector<const char*> extensions(sdlExtensions, sdlExtensions + sdlExtensionCount);
    
    VkApplicationInfo appInfo{};
    appInfo.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    appInfo.pApplicationName = "PBR Renderer";
    appInfo.applicationVersion = VK_MAKE_VERSION(1, 0, 0);
    appInfo.pEngineName = "PBR Engine";
    appInfo.engineVersion = VK_MAKE_VERSION(1, 0, 0);
    appInfo.apiVersion = VK_API_VERSION_1_2;
    
    VkInstanceCreateInfo createInfo{};
    createInfo.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    createInfo.pApplicationInfo = &appInfo;

    bool validate = IsValidationRequested();
    if (validate && !HasValidationLayer()) {
        // An error, so that the tests do not pass without having checked anything
        METAGFX_ERROR << "METAGFX_VALIDATION is set, but the Vulkan validation layers are not installed";
        ++m_ValidationErrors;
        validate = false;
    }
    // Synchronization is not checked by default
    const VkValidationFeatureEnableEXT synchronization = VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT;
    VkValidationFeaturesEXT validationFeatures{};
    validationFeatures.sType = VK_STRUCTURE_TYPE_VALIDATION_FEATURES_EXT;
    validationFeatures.enabledValidationFeatureCount = 1;
    validationFeatures.pEnabledValidationFeatures = &synchronization;
    if (validate) {
        extensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
        createInfo.enabledLayerCount = 1;
        createInfo.ppEnabledLayerNames = &VALIDATION_LAYER;
        createInfo.pNext = &validationFeatures;
    }
    
    // Enable portability enumeration for macOS
    #ifdef __APPLE__
    createInfo.flags |= VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR;
    extensions.push_back(VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME);
    extensions.push_back(VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME);
    #endif
    createInfo.enabledExtensionCount = static_cast<uint32>(extensions.size());
    createInfo.ppEnabledExtensionNames = extensions.data();
    
    VK_CHECK(vkCreateInstance(&createInfo, nullptr, &m_Context.instance));
    
    if (validate && m_Context.instance != VK_NULL_HANDLE) {
        VkDebugUtilsMessengerCreateInfoEXT messengerInfo{};
        messengerInfo.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT;
        messengerInfo.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
        messengerInfo.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT;
        messengerInfo.pfnUserCallback = OnValidationMessage;
        messengerInfo.pUserData = &m_ValidationErrors;
        const auto createMessenger = reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(
            vkGetInstanceProcAddr(m_Context.instance, "vkCreateDebugUtilsMessengerEXT"));
        VK_CHECK(createMessenger(m_Context.instance, &messengerInfo, nullptr, &m_DebugMessenger));
        METAGFX_INFO << "Vulkan validation layers enabled";
    }

    // Create surface
    if (window && !SDL_Vulkan_CreateSurface(window, m_Context.instance, nullptr, &m_Context.surface)) {
        METAGFX_ERROR << "Failed to create Vulkan surface: " << SDL_GetError();
    }
}

void VulkanDevice::PickPhysicalDevice() {
    uint32 deviceCount = 0;
    vkEnumeratePhysicalDevices(m_Context.instance, &deviceCount, nullptr);
    
    if (deviceCount == 0) {
        METAGFX_ERROR << "Failed to find GPUs with Vulkan support";
        return;
    }
    
    std::vector<VkPhysicalDevice> devices(deviceCount);
    vkEnumeratePhysicalDevices(m_Context.instance, &deviceCount, devices.data());
    
    // Just pick the first device for now
    m_Context.physicalDevice = devices[0];
    
    vkGetPhysicalDeviceProperties(m_Context.physicalDevice, &m_Context.deviceProperties);
    vkGetPhysicalDeviceFeatures(m_Context.physicalDevice, &m_Context.deviceFeatures);
    vkGetPhysicalDeviceMemoryProperties(m_Context.physicalDevice, &m_Context.memoryProperties);

    METAGFX_INFO << "Selected GPU: " << m_Context.deviceProperties.deviceName;
}

namespace {

constexpr const char* RAY_TRACING_EXTENSIONS[] = { VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME,
                                                   VK_KHR_RAY_QUERY_EXTENSION_NAME,
                                                   VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME };

// The features of ray tracing, linked to each other
struct RayTracingFeatures {
    VkPhysicalDeviceBufferDeviceAddressFeatures address{};
    VkPhysicalDeviceAccelerationStructureFeaturesKHR structure{};
    VkPhysicalDeviceRayQueryFeaturesKHR query{};

    RayTracingFeatures() {
        address.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES;
        address.pNext = &structure;
        structure.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR;
        structure.pNext = &query;
        query.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR;
    }
    RayTracingFeatures(const RayTracingFeatures&) = delete;
    RayTracingFeatures& operator=(const RayTracingFeatures&) = delete;
};

} // namespace

bool VulkanDevice::SupportsRayTracing() const {
    if (m_Context.deviceProperties.apiVersion < VK_API_VERSION_1_2) return false;

    uint32 count = 0;
    vkEnumerateDeviceExtensionProperties(m_Context.physicalDevice, nullptr, &count, nullptr);
    std::vector<VkExtensionProperties> available(count);
    vkEnumerateDeviceExtensionProperties(m_Context.physicalDevice, nullptr, &count, available.data());
    for (const char* name : RAY_TRACING_EXTENSIONS) {
        const bool found = std::any_of(available.begin(), available.end(), [name](const VkExtensionProperties& extension) {
            return std::strcmp(extension.extensionName, name) == 0;
        });
        if (!found) return false;
    }

    RayTracingFeatures supported;
    VkPhysicalDeviceFeatures2 features{};
    features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
    features.pNext = &supported.address;
    vkGetPhysicalDeviceFeatures2(m_Context.physicalDevice, &features);
    return supported.address.bufferDeviceAddress && supported.structure.accelerationStructure && supported.query.rayQuery;
}

void VulkanDevice::CreateLogicalDevice() {
    // Find queue families
    uint32 queueFamilyCount = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(m_Context.physicalDevice, &queueFamilyCount, nullptr);
    
    std::vector<VkQueueFamilyProperties> queueFamilies(queueFamilyCount);
    vkGetPhysicalDeviceQueueFamilyProperties(m_Context.physicalDevice, &queueFamilyCount, queueFamilies.data());
    
    // Find graphics and present queue families
    for (uint32 i = 0; i < queueFamilyCount; i++) {
        if (queueFamilies[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) {
            m_Context.graphicsQueueFamily = i;
        }
        
        VkBool32 presentSupport = false;
        if (m_Context.surface != VK_NULL_HANDLE) {
            vkGetPhysicalDeviceSurfaceSupportKHR(m_Context.physicalDevice, i, m_Context.surface, &presentSupport);
        }
        if (presentSupport) {
            m_Context.presentQueueFamily = i;
        }
    }
    
    if (m_Context.surface == VK_NULL_HANDLE) {
        m_Context.presentQueueFamily = m_Context.graphicsQueueFamily;
    }

    // Create queue create infos
    std::vector<VkDeviceQueueCreateInfo> queueCreateInfos;
    float queuePriority = 1.0f;
    
    VkDeviceQueueCreateInfo queueCreateInfo{};
    queueCreateInfo.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    queueCreateInfo.queueFamilyIndex = m_Context.graphicsQueueFamily;
    queueCreateInfo.queueCount = 1;
    queueCreateInfo.pQueuePriorities = &queuePriority;
    queueCreateInfos.push_back(queueCreateInfo);
    
    // Device features
    VkPhysicalDeviceFeatures supportedFeatures{};
    vkGetPhysicalDeviceFeatures(m_Context.physicalDevice, &supportedFeatures);
    VkPhysicalDeviceFeatures deviceFeatures{};
    deviceFeatures.samplerAnisotropy = supportedFeatures.samplerAnisotropy;
    deviceFeatures.fillModeNonSolid = VK_TRUE; // For wireframe mode
    deviceFeatures.fragmentStoresAndAtomics = VK_TRUE; // Required for storage buffers in fragment shaders
    deviceFeatures.vertexPipelineStoresAndAtomics = VK_TRUE; // Required for storage buffers in vertex shaders

    // NOTE: Dynamic rendering causes issues with MoltenVK on macOS
    // We'll use traditional render passes for now

    // Device extensions
    std::vector<const char*> deviceExtensions;
    if (m_Context.surface != VK_NULL_HANDLE) {
        deviceExtensions.push_back(VK_KHR_SWAPCHAIN_EXTENSION_NAME);
    }

    #ifdef __APPLE__
    deviceExtensions.push_back("VK_KHR_portability_subset");
    #endif

    RayTracingFeatures rayTracingFeatures;
    const bool rayTracing = SupportsRayTracing();
    if (rayTracing) {
        rayTracingFeatures.address.bufferDeviceAddress = VK_TRUE;
        rayTracingFeatures.structure.accelerationStructure = VK_TRUE;
        rayTracingFeatures.query.rayQuery = VK_TRUE;
        deviceExtensions.insert(deviceExtensions.end(), std::begin(RAY_TRACING_EXTENSIONS), std::end(RAY_TRACING_EXTENSIONS));
    }

    VkDeviceCreateInfo createInfo{};
    createInfo.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    if (rayTracing) createInfo.pNext = &rayTracingFeatures.address;
    createInfo.queueCreateInfoCount = static_cast<uint32>(queueCreateInfos.size());
    createInfo.pQueueCreateInfos = queueCreateInfos.data();
    createInfo.pEnabledFeatures = &deviceFeatures;
    createInfo.enabledExtensionCount = static_cast<uint32>(deviceExtensions.size());
    createInfo.ppEnabledExtensionNames = deviceExtensions.data();
    
    VK_CHECK(vkCreateDevice(m_Context.physicalDevice, &createInfo, nullptr, &m_Context.device));
    
    vkGetDeviceQueue(m_Context.device, m_Context.graphicsQueueFamily, 0, &m_Context.graphicsQueue);
    vkGetDeviceQueue(m_Context.device, m_Context.presentQueueFamily, 0, &m_Context.presentQueue);

    if (rayTracing) {
        VulkanRayTracing& functions = m_Context.rayTracing;
        const auto load = [this](auto& function, const char* name) {
            function = reinterpret_cast<std::remove_reference_t<decltype(function)>>(vkGetDeviceProcAddr(m_Context.device, name));
            return function != nullptr;
        };
        functions.available = load(functions.create, "vkCreateAccelerationStructureKHR") &&
                              load(functions.destroy, "vkDestroyAccelerationStructureKHR") &&
                              load(functions.getBuildSizes, "vkGetAccelerationStructureBuildSizesKHR") &&
                              load(functions.getAddress, "vkGetAccelerationStructureDeviceAddressKHR") &&
                              load(functions.cmdBuild, "vkCmdBuildAccelerationStructuresKHR");

        VkPhysicalDeviceAccelerationStructurePropertiesKHR structureProperties{};
        structureProperties.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_PROPERTIES_KHR;
        VkPhysicalDeviceProperties2 properties{};
        properties.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
        properties.pNext = &structureProperties;
        vkGetPhysicalDeviceProperties2(m_Context.physicalDevice, &properties);
        functions.scratchAlignment = std::max(structureProperties.minAccelerationStructureScratchOffsetAlignment, 1u);
    }
}

void VulkanDevice::CreateCommandPool() {
    VkCommandPoolCreateInfo poolInfo{};
    poolInfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    poolInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    poolInfo.queueFamilyIndex = m_Context.graphicsQueueFamily;

    VK_CHECK(vkCreateCommandPool(m_Context.device, &poolInfo, nullptr, &m_CommandPool));
    m_Context.commandPool = m_CommandPool;
}

Ref<Buffer> VulkanDevice::CreateBuffer(const BufferDesc& desc) {
    return CreateRef<VulkanBuffer>(m_Context, desc);
}

Ref<Texture> VulkanDevice::CreateTexture(const TextureDesc& desc) {
    return CreateRef<VulkanTexture>(m_Context, desc);
}

Ref<Sampler> VulkanDevice::CreateSampler(const SamplerDesc& desc) {
    return CreateRef<VulkanSampler>(m_Context, desc);
}

Ref<Framebuffer> VulkanDevice::CreateFramebuffer(const FramebufferDesc& desc) {
    return CreateRef<VulkanFramebuffer>(m_Context.device, desc);
}

Ref<DescriptorSet> VulkanDevice::CreateDescriptorSet(const DescriptorSetDesc& desc) {
    // Use numFrames=1 to disable internal double-buffering since we handle it at Application level
    return CreateRef<VulkanDescriptorSet>(m_Context, desc, 1);
}

void VulkanDevice::SetActiveDescriptorSetLayout(Ref<DescriptorSet> descriptorSet) {
    if (descriptorSet) {
        m_DescriptorSetLayout = std::static_pointer_cast<VulkanDescriptorSet>(descriptorSet)->GetLayout();
    }
}

Ref<Shader> VulkanDevice::CreateShader(const ShaderDesc& desc) {
    return CreateRef<VulkanShader>(m_Context, desc);
}

Ref<Pipeline> VulkanDevice::CreateGraphicsPipeline(const PipelineDesc& desc) {
    auto swapChain = std::static_pointer_cast<VulkanSwapChain>(m_SwapChain);
    
    VkAttachmentDescription colorAttachment{};
    colorAttachment.format = ToVulkanFormat(swapChain ? swapChain->GetFormat() : Format::B8G8R8A8_UNORM);
    colorAttachment.samples = VK_SAMPLE_COUNT_1_BIT;
    colorAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    colorAttachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    colorAttachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    colorAttachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    colorAttachment.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    colorAttachment.finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;

    VkAttachmentReference colorAttachmentRef{};
    colorAttachmentRef.attachment = 0;
    colorAttachmentRef.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

    // Add depth attachment for compatibility with runtime render pass
    VkAttachmentDescription depthAttachment{};
    depthAttachment.format = VK_FORMAT_D32_SFLOAT;
    depthAttachment.samples = VK_SAMPLE_COUNT_1_BIT;
    depthAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    depthAttachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    depthAttachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    depthAttachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    depthAttachment.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    depthAttachment.finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

    VkAttachmentReference depthAttachmentRef{};
    depthAttachmentRef.attachment = desc.depthOnly ? 0 : 1;
    depthAttachmentRef.layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

    // Must match the render pass that VulkanCommandBuffer::BeginRendering creates
    std::vector<VkAttachmentDescription> attachments;
    if (!desc.depthOnly) {
        attachments.push_back(colorAttachment);
    }
    attachments.push_back(depthAttachment);

    VkSubpassDescription subpass{};
    subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpass.colorAttachmentCount = desc.depthOnly ? 0 : 1;
    subpass.pColorAttachments = desc.depthOnly ? nullptr : &colorAttachmentRef;
    subpass.pDepthStencilAttachment = &depthAttachmentRef;

    VkRenderPassCreateInfo renderPassInfo{};
    renderPassInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    renderPassInfo.attachmentCount = static_cast<uint32_t>(attachments.size());
    renderPassInfo.pAttachments = attachments.data();
    renderPassInfo.subpassCount = 1;
    renderPassInfo.pSubpasses = &subpass;
    
    VkRenderPass renderPass;
    VK_CHECK(vkCreateRenderPass(m_Context.device, &renderPassInfo, nullptr, &renderPass));
    
    // Create pipeline with descriptor set layout
    // Note: m_DescriptorSetLayout should be set by the application before creating the pipeline
    auto pipeline = CreateRef<VulkanPipeline>(m_Context, desc, renderPass, m_DescriptorSetLayout);

    // Only needed to describe attachment compatibility during pipeline creation
    vkDestroyRenderPass(m_Context.device, renderPass, nullptr);

    return pipeline;
}

Ref<Pipeline> VulkanDevice::CreateComputePipeline(const ComputePipelineDesc& desc) {
    return CreateRef<VulkanPipeline>(m_Context, desc);
}

Ref<AccelerationStructure> VulkanDevice::CreateAccelerationStructure(const AccelerationStructureDesc& desc) {
    if (!m_Context.rayTracing.available) return GraphicsDevice::CreateAccelerationStructure(desc);
    auto structure = CreateRef<VulkanAccelerationStructure>(m_Context, desc);
    return structure->GetHandle() != VK_NULL_HANDLE ? structure : nullptr;
}

Ref<CommandBuffer> VulkanDevice::CreateCommandBuffer() {
    return CreateRef<VulkanCommandBuffer>(m_Context, m_CommandPool);
}

void VulkanDevice::SubmitCommandBuffer(Ref<CommandBuffer> commandBuffer) {
    if (!m_SwapChain) {
        SubmitAndWait(commandBuffer);
        return;
    }

    auto vkCmd = std::static_pointer_cast<VulkanCommandBuffer>(commandBuffer);
    auto swapChain = std::static_pointer_cast<VulkanSwapChain>(m_SwapChain);
    
    VkSubmitInfo submitInfo{};
    submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    
    VkSemaphore waitSemaphores[] = { swapChain->GetImageAvailableSemaphore() };
    VkPipelineStageFlags waitStages[] = { VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT };
    submitInfo.waitSemaphoreCount = 1;
    submitInfo.pWaitSemaphores = waitSemaphores;
    submitInfo.pWaitDstStageMask = waitStages;
    
    VkCommandBuffer cmdBuffer = vkCmd->GetHandle();
    submitInfo.commandBufferCount = 1;
    submitInfo.pCommandBuffers = &cmdBuffer;
    
    VkSemaphore signalSemaphores[] = { swapChain->GetRenderFinishedSemaphore() };
    submitInfo.signalSemaphoreCount = 1;
    submitInfo.pSignalSemaphores = signalSemaphores;
    
    VkFence fence = swapChain->GetInFlightFence();

    // NO fence wait/reset here - that will be done in Present before acquiring next image
    VkResult result = vkQueueSubmit(m_Context.graphicsQueue, 1, &submitInfo, fence);
    if (result != VK_SUCCESS) {
        METAGFX_ERROR << "Failed to submit command buffer: " << result;
    }

    const uint32 frame = swapChain->GetCurrentFrame();
    if (frame >= m_SubmittedCommandBuffers.size()) {
        m_SubmittedCommandBuffers.resize(frame + 1);
    }
    m_SubmittedCommandBuffers[frame] = commandBuffer;
}

void VulkanDevice::SubmitAndWait(Ref<CommandBuffer> commandBuffer) {
    VkCommandBuffer handle = std::static_pointer_cast<VulkanCommandBuffer>(commandBuffer)->GetHandle();

    // Its own fence: those of the swap chain belong to the frames in flight
    VkFenceCreateInfo fenceInfo{};
    fenceInfo.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    VkFence fence = VK_NULL_HANDLE;
    VK_CHECK(vkCreateFence(m_Context.device, &fenceInfo, nullptr, &fence));

    VkSubmitInfo submitInfo{};
    submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submitInfo.commandBufferCount = 1;
    submitInfo.pCommandBuffers = &handle;

    VkResult result = vkQueueSubmit(m_Context.graphicsQueue, 1, &submitInfo, fence);
    if (result == VK_SUCCESS) {
        result = vkWaitForFences(m_Context.device, 1, &fence, VK_TRUE, UINT64_MAX);
    }
    if (result != VK_SUCCESS) {
        METAGFX_ERROR << "SubmitAndWait failed: " << result;
    }
    vkDestroyFence(m_Context.device, fence, nullptr);
}

void VulkanDevice::WaitIdle() {
    if (m_Context.device != VK_NULL_HANDLE) {
        vkDeviceWaitIdle(m_Context.device);
    }
}

uint32 VulkanDevice::FindMemoryType(uint32 typeFilter, VkMemoryPropertyFlags properties) {
    for (uint32 i = 0; i < m_Context.memoryProperties.memoryTypeCount; i++) {
        if ((typeFilter & (1 << i)) && 
            (m_Context.memoryProperties.memoryTypes[i].propertyFlags & properties) == properties) {
            return i;
        }
    }
    
    METAGFX_ERROR << "Failed to find suitable memory type";
    return 0;
}

} // namespace rhi
} // namespace metagfx