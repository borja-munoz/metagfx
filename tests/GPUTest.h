// ============================================================================
// tests/GPUTest.h
// Tests that run on every backend of the build
// ============================================================================
#pragma once

#include "Test.h"
#include "metagfx/rhi/GraphicsDevice.h"

#include <SDL3/SDL.h>

namespace metagfx::test {

// Twice, since the application can return to a backend it has left
inline void RunOnBackend(rhi::GraphicsAPI api, SDL_WindowFlags flags, void (*run)(const Ref<rhi::GraphicsDevice>&)) {
    CHECK(SDL_Init(SDL_INIT_VIDEO));
    for (int i = 0; i < 2; ++i) {
        SDL_Window* window = SDL_CreateWindow("GPU test", 64, 64, flags | SDL_WINDOW_HIDDEN);
        CHECK(window != nullptr);
        if (!window) return;
        if (Ref<rhi::GraphicsDevice> device = rhi::CreateGraphicsDevice(api, window)) {
            run(device);
            device->WaitIdle();
        } else {
            CHECK(!"No device");
        }
        SDL_DestroyWindow(window);
    }
}

} // namespace metagfx::test

#ifdef METAGFX_USE_VULKAN
#define VULKAN_TEST(name) TEST(name##_Vulkan) { metagfx::test::RunOnBackend(metagfx::rhi::GraphicsAPI::Vulkan, SDL_WINDOW_VULKAN, name); }
#else
#define VULKAN_TEST(name)
#endif
#ifdef METAGFX_USE_METAL
#define METAL_TEST(name) TEST(name##_Metal) { metagfx::test::RunOnBackend(metagfx::rhi::GraphicsAPI::Metal, SDL_WINDOW_METAL, name); }
#else
#define METAL_TEST(name)
#endif
#ifdef METAGFX_USE_WEBGPU
#define WEBGPU_TEST(name) TEST(name##_WebGPU) { metagfx::test::RunOnBackend(metagfx::rhi::GraphicsAPI::WebGPU, 0, name); }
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
