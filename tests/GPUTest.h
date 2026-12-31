// ============================================================================
// tests/GPUTest.h
// Tests that run on every backend of the build, without a window
// ============================================================================
#pragma once

#include "Test.h"
#include "metagfx/rhi/GraphicsDevice.h"

namespace metagfx::test {

// Twice, since the application can return to a backend it has left
inline void RunOnBackend(rhi::GraphicsAPI api, void (*run)(const Ref<rhi::GraphicsDevice>&)) {
    for (int i = 0; i < 2; ++i) {
        if (Ref<rhi::GraphicsDevice> device = rhi::CreateGraphicsDevice(api, nullptr)) {
            run(device);
            device->WaitIdle();
            CHECK(device->GetValidationErrorCount() == 0);
        } else {
            CHECK(!"No device");
        }
    }
}

} // namespace metagfx::test

#ifdef METAGFX_USE_VULKAN
#define VULKAN_TEST(name) TEST(name##_Vulkan) { metagfx::test::RunOnBackend(metagfx::rhi::GraphicsAPI::Vulkan, name); }
#else
#define VULKAN_TEST(name)
#endif
#ifdef METAGFX_USE_METAL
#define METAL_TEST(name) TEST(name##_Metal) { metagfx::test::RunOnBackend(metagfx::rhi::GraphicsAPI::Metal, name); }
#else
#define METAL_TEST(name)
#endif
#ifdef METAGFX_USE_WEBGPU
#define WEBGPU_TEST(name) TEST(name##_WebGPU) { metagfx::test::RunOnBackend(metagfx::rhi::GraphicsAPI::WebGPU, name); }
#else
#define WEBGPU_TEST(name)
#endif

// The body gets the device as "device"
#define GPU_TEST(name)                                                  \
    static void name(const metagfx::Ref<metagfx::rhi::GraphicsDevice>&); \
    VULKAN_TEST(name)                                                   \
    METAL_TEST(name)                                                    \
    WEBGPU_TEST(name)                                                   \
    static void name(const metagfx::Ref<metagfx::rhi::GraphicsDevice>& device)
