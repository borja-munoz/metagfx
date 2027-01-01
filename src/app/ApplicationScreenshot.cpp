// ============================================================================
// src/app/ApplicationScreenshot.cpp
// --screenshot: saves one frame without the UI and exits, for the image tests
// ============================================================================
#include "Application.h"
#include "metagfx/core/Logger.h"
#include "metagfx/rhi/Buffer.h"
#include "metagfx/rhi/CommandBuffer.h"
#include "metagfx/rhi/GraphicsDevice.h"
#include "metagfx/rhi/SwapChain.h"
#include "metagfx/rhi/Texture.h"
#include <SDL3/SDL.h>

namespace metagfx {

namespace {

// Later than the first one, so that both frames in flight have been used
constexpr uint32 SCREENSHOT_FRAME = 4;

uint32 GetRowSize(uint32 width) {
    return (width * 4 + 255) / 256 * 256;
}

} // namespace

bool Application::IsScreenshotFrame() const {
    return !m_Config.screenshot.empty() && m_FrameNumber == SCREENSHOT_FRAME;
}

// Before recording the frame, since it creates resources
void Application::PrepareScreenshot() {
    using namespace rhi;

    const auto swapChain = m_Device->GetSwapChain();
    TextureDesc textureDesc{};
    textureDesc.width = swapChain->GetWidth();
    textureDesc.height = swapChain->GetHeight();
    textureDesc.format = swapChain->GetFormat();  // Pipelines are created for this format
    textureDesc.usage = TextureUsage::ColorAttachment | TextureUsage::Sampled | TextureUsage::TransferSrc;
    textureDesc.debugName = "Screenshot";
    m_ScreenshotTexture = m_Device->CreateTexture(textureDesc);

    BufferDesc bufferDesc{};
    bufferDesc.size = static_cast<uint64>(GetRowSize(textureDesc.width)) * textureDesc.height;
    bufferDesc.usage = BufferUsage::TransferDst;
    bufferDesc.memoryUsage = MemoryUsage::GPUToCPU;
    bufferDesc.debugName = "Screenshot";
    m_ScreenshotBuffer = m_Device->CreateBuffer(bufferDesc);
}

void Application::CopyScreenshot(rhi::CommandBuffer& cmd) {
    cmd.CopyTextureToBuffer(m_ScreenshotTexture, m_ScreenshotBuffer, GetRowSize(m_ScreenshotTexture->GetWidth()));
    cmd.BufferMemoryBarrier(m_ScreenshotBuffer, rhi::BufferAccess::CopyWrite, rhi::BufferAccess::HostRead);
}

void Application::SaveScreenshot() {
    m_Device->WaitIdle();
    m_Running = false;

    if (m_Config.shadows != ApplicationConfig::Shadows::Maps && !UsesTracedShadows()) {
        METAGFX_ERROR << "Screenshot: the shadows could not be ray traced";
        return;
    }
    if (UsesTracedShadows() && m_Config.rayTracing != rhi::RayTracingSupport::None &&
        m_ShadowsUseHardware != (m_Config.rayTracing == rhi::RayTracingSupport::Hardware)) {
        METAGFX_ERROR << "Screenshot: the shadows were traced on the other path";
        return;
    }

    if (m_Config.view && !m_ShowRayTracedView) {
        METAGFX_ERROR << "Screenshot: the view could not be ray traced";
        return;
    }
    if (m_Config.view && m_Config.rayTracing != rhi::RayTracingSupport::None &&
        m_RayTracingScene->GetPath() != m_Config.rayTracing) {
        METAGFX_ERROR << "Screenshot: the view was traced on the other path";
        return;
    }

    const rhi::Format format = m_ScreenshotTexture->GetFormat();
    const bool isBGR = format == rhi::Format::B8G8R8A8_UNORM || format == rhi::Format::B8G8R8A8_SRGB;
    SDL_Surface* image = nullptr;
    if (void* pixels = m_ScreenshotBuffer->Map()) {
        // The alpha channel means nothing here
        const int width = static_cast<int>(m_ScreenshotTexture->GetWidth());
        SDL_Surface* surface = SDL_CreateSurfaceFrom(width, static_cast<int>(m_ScreenshotTexture->GetHeight()),
                                                     isBGR ? SDL_PIXELFORMAT_BGRX32 : SDL_PIXELFORMAT_RGBX32, pixels,
                                                     static_cast<int>(GetRowSize(m_ScreenshotTexture->GetWidth())));
        if (surface) image = SDL_ConvertSurface(surface, SDL_PIXELFORMAT_RGB24);
        SDL_DestroySurface(surface);
        m_ScreenshotBuffer->Unmap();
    }
    const bool saved = image && SDL_SavePNG(image, m_Config.screenshot.c_str());
    SDL_DestroySurface(image);

    const uint32 validationErrors = m_Device->GetValidationErrorCount();
    if (!saved) {
        METAGFX_ERROR << "Could not save the screenshot: " << SDL_GetError();
    } else if (validationErrors > 0) {
        METAGFX_ERROR << "Screenshot saved, but there were " << validationErrors << " validation error(s)";
    } else {
        METAGFX_INFO << "Screenshot saved: " << m_Config.screenshot;
        m_ExitCode = 0;
    }
}

} // namespace metagfx
