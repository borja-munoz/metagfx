// ============================================================================
// src/app/ApplicationScreenshot.cpp
// --screenshot: saves one frame without the UI and exits, for the image tests
// ============================================================================
#include "Application.h"
#include "metagfx/core/Logger.h"
#include "metagfx/renderer/PathTracer.h"
#include "metagfx/rhi/Buffer.h"
#include "metagfx/rhi/CommandBuffer.h"
#include "metagfx/rhi/GraphicsDevice.h"
#include "metagfx/rhi/SwapChain.h"
#include "metagfx/rhi/Texture.h"
#include "metagfx/scene/Camera.h"
#include "metagfx/scene/Mesh.h"
#include "metagfx/scene/Model.h"
#include "metagfx/scene/Scene.h"
#include "metagfx/utils/TextureUtils.h"
#include <SDL3/SDL.h>

#include <chrono>
#include <cmath>

namespace metagfx {

namespace {

// Later than the first one, so that both frames in flight have been used
constexpr uint32 SCREENSHOT_FRAME = 4;

uint32 GetRowSize(uint32 width) {
    return (width * 4 + 255) / 256 * 256;
}

} // namespace

bool Application::IsScreenshotFrame() const {
    if (m_Config.screenshot.empty()) return false;
    if (m_ShowRayTracedView && ShowsPathTracedView() && m_Config.pathTracedSamples == 0) {
        return m_PathTracedView && m_PathTracedView->GetSamples() == m_PathTracedViewSettings.samples;
    }
    return m_FrameNumber == SCREENSHOT_FRAME;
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
    if (m_Config.pathTracedSamples > 0) {
        SavePathTracedImage();
        return;
    }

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

// Empty if the GPU cannot do it
std::vector<glm::vec3> Application::RenderPathsOnGPU(const Camera& camera, const PathTracerSettings& settings,
                                                     const std::function<void(float)>& progress) {
    if (!EnsureRayTracingLights()) return {};
    const auto tracer = GPUPathTracer::Create(m_Device, *m_RayTracingScene, *m_RayTracingMaterials, MakePathTracerLighting());
    return tracer ? tracer->Render(camera, settings, progress) : std::vector<glm::vec3>{};
}

// With the current camera and exposure, in the size that was asked for
void Application::SavePathTracedImage() {
    PathTracerSettings settings;
    settings.width = m_Config.width;
    settings.height = m_Config.height;
    settings.samples = m_Config.pathTracedSamples;
    settings.exactGlass = m_Config.exactGlass;
    Camera camera = *m_Camera;
    camera.SetAspectRatio(static_cast<float>(settings.width) / static_cast<float>(settings.height));
    int shownTenths = 0;
    const auto showProgress = [&shownTenths](float finished) {
        const int tenths = static_cast<int>(10.0f * finished);
        if (tenths > shownTenths) METAGFX_INFO << "Path tracer: " << 10 * tenths << "%";
        shownTenths = tenths;
    };

    std::vector<glm::vec3> image;
    auto start = std::chrono::steady_clock::now();
    const char* path = "the CPU";
    if (!m_Config.pathTraceOnCPU) {
        image = RenderPathsOnGPU(camera, settings, showProgress);
        if (image.empty()) {
            METAGFX_WARN << "Path tracer: the GPU cannot do this, so the CPU does";
        } else {
            const bool hardware = m_RayTracingScene->GetPath() == rhi::RayTracingSupport::Hardware;
            path = hardware ? "the GPU, in hardware" : "the GPU, in a compute shader";
            if (m_Config.rayTracing != rhi::RayTracingSupport::None && m_RayTracingScene->GetPath() != m_Config.rayTracing) {
                METAGFX_ERROR << "Path tracer: the scene was traced on the other path";
                return;
            }
        }
    }
    if (image.empty()) {
        if (!EnsureSceneBVH()) {
            METAGFX_ERROR << "Path tracer: there is nothing to trace";
            return;
        }
        const PathTracer tracer(*m_SceneBVH, GetMeshViews(), GetMeshMaterials(), m_InstanceTransforms, MakePathTracerLighting());
        start = std::chrono::steady_clock::now();
        image = tracer.Render(camera, settings, showProgress);
    }
    const std::chrono::duration<float> seconds = std::chrono::steady_clock::now() - start;
    METAGFX_INFO << "Path tracer: " << settings.samples << " samples per pixel in " << seconds.count() << " s on " << path;

    const uint32 validationErrors = m_Device->GetValidationErrorCount();
    if (!SaveHDRImage(m_Config.screenshot, image, settings.width, settings.height)) return;
    if (validationErrors > 0) METAGFX_ERROR << "There were " << validationErrors << " validation error(s)";
    else m_ExitCode = 0;
}

// Linear colors as PFM, or with the current exposure as PNG
bool Application::SaveHDRImage(const std::string& path, const std::vector<glm::vec3>& colors, uint32 width, uint32 height) const {
    bool saved = false;
    if (path.ends_with(".pfm")) {
        saved = utils::SavePFMImage(path, &colors[0].x, width, height);
    } else {
        std::vector<uint8> pixels;
        pixels.reserve(3 * colors.size());
        for (const glm::vec3& color : colors) {  // As displayColor() in shading.glsl
            const glm::vec3 shown = glm::pow(glm::clamp(color * m_Exposure, 0.0f, 1.0f), glm::vec3(1.0f / 2.2f));
            for (int i = 0; i < 3; ++i) pixels.push_back(static_cast<uint8>(std::lround(255.0f * shown[i])));
        }
        SDL_Surface* surface = SDL_CreateSurfaceFrom(static_cast<int>(width), static_cast<int>(height), SDL_PIXELFORMAT_RGB24,
                                                     pixels.data(), 3 * static_cast<int>(width));
        saved = surface && SDL_SavePNG(surface, path.c_str());
        SDL_DestroySurface(surface);
    }
    if (saved) METAGFX_INFO << "Path-traced image saved: " << path;
    else METAGFX_ERROR << "Could not save the path-traced image: " << path;
    return saved;
}

} // namespace metagfx
