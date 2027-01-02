// ============================================================================
// src/app/ApplicationEnvironment.cpp
//
// Sky and camera of PBRT scenes: skybox, image-based lighting maps, flat ambient color
// and field of view. Leaving such a scene restores the defaults and the view settings.
// ============================================================================
#include "Application.h"
#include "metagfx/core/Logger.h"
#include "metagfx/renderer/SkyLight.h"
#include "metagfx/rhi/GraphicsDevice.h"
#include "metagfx/rhi/Texture.h"
#include "metagfx/scene/Camera.h"
#include "metagfx/scene/Model.h"
#include "metagfx/scene/pbrt/PbrtLoader.h"
#include "metagfx/utils/TextureUtils.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <thread>
#include <vector>

namespace metagfx {

namespace {

// From the light of each direction
template <typename Radiance>
Ref<const SkyLight> MakeSkyLight(uint32 size, const Radiance& radiance) {
    constexpr uint32 STEPS = 4;
    std::vector<glm::vec3> pixels(static_cast<size_t>(size) * size);
    std::atomic<uint32> nextRow{ 0 };
    const auto work = [&]() {
        for (uint32 y = nextRow++; y < size; y = nextRow++) {
            for (uint32 x = 0; x < size; ++x) {
                glm::vec3 sum(0.0f);
                for (uint32 i = 0; i < STEPS * STEPS; ++i) {
                    const glm::vec2 inside = (glm::vec2(i % STEPS, i / STEPS) + 0.5f) / static_cast<float>(STEPS);
                    sum += radiance(SkyLight::GetDirection((glm::vec2(x, y) + inside) / static_cast<float>(size)));
                }
                pixels[static_cast<size_t>(y) * size + x] = sum / static_cast<float>(STEPS * STEPS);
            }
        }
    };
    std::vector<std::thread> threads;
    for (uint32 i = 1; i < std::thread::hardware_concurrency(); ++i) threads.emplace_back(work);
    work();
    for (std::thread& thread : threads) thread.join();
    return CreateRef<SkyLight>(size, pixels, glm::mat3(1.0f));
}

Ref<const SkyLight> MakeSkyLight(const utils::HDRImageData& image, const glm::mat3& worldToLight) {
    std::vector<glm::vec3> pixels;
    if (image.width == image.height) {
        for (size_t i = 0; i < static_cast<size_t>(image.width) * image.height; ++i) {
            const float* pixel = image.pixels + i * image.channels;
            pixels.emplace_back(pixel[0], pixel[1], pixel[2]);
        }
        return CreateRef<SkyLight>(image.width, pixels, worldToLight);
    }
    // Equirectangular: to the layout of the path tracer, with about as many pixels
    const uint32 size = static_cast<uint32>(std::ceil(std::sqrt(static_cast<double>(image.width) * image.height)));
    return MakeSkyLight(size, [&](const glm::vec3& direction) { return utils::SampleEnvironment(image, glm::mat3(1.0f), direction); });
}

} // namespace

// What lights the scene in the path tracer. Without lights of its own, that is the application's environment, unless it
// is turned off. Null if there is no sky.
Ref<const SkyLight> Application::GetPathTracerSky() {
    if (m_SkyLight || !m_HasDefaultLights || !m_UseDefaultSky) return m_SkyLight;
    if (!m_DefaultSkyLight && !m_DefaultSkyFailed) {
        const utils::CubemapPixels environment = utils::LoadDDSCubemapPixels(METAGFX_ASSETS_DIR "/envmaps/environment.dds");
        m_DefaultSkyFailed = environment.size == 0;  // The default lights are used then
        if (!m_DefaultSkyFailed) {
            // About as many pixels per angle
            m_DefaultSkyLight = MakeSkyLight(2 * environment.size, [&](const glm::vec3& direction) { return environment.Sample(direction); });
        }
    }
    return m_DefaultSkyLight;
}

void Application::RestoreDefaultEnvironment() {
    m_HasSkyAmbient = false;
    m_SkyLight.reset();
    if (m_EnvironmentMap == m_DefaultEnvironment.skybox) return;

    m_Device->WaitIdle();  // The previous frame may still be using the scene's maps
    m_EnvironmentMap = m_DefaultEnvironment.skybox;
    m_IrradianceMap  = m_DefaultEnvironment.irradiance;
    m_PrefilteredMap = m_DefaultEnvironment.prefiltered;
    RecreateSkyboxDescriptorSets();
    // Mesh descriptor sets are rebuilt by the model load that follows
}

void Application::EnterPbrtView() {
    // PBRT scenes are self-contained: hide the ground plane and skybox so they don't
    // intrude on the scene's own geometry and environment
    if (!m_ViewBeforePbrt) {
        m_ViewBeforePbrt = ViewSettings{ m_ShowGroundPlane, m_ShowSkybox };
    }
    m_ShowGroundPlane = false;
    m_ShowSkybox      = false;
}

void Application::LeavePbrtView() {
    if (!m_ViewBeforePbrt) return;
    m_ShowGroundPlane = m_ViewBeforePbrt->groundPlane;
    m_ShowSkybox      = m_ViewBeforePbrt->skybox;
    m_ViewBeforePbrt.reset();
}

void Application::ApplyPbrtCamera(const PbrtCameraParams& camera) {
    m_LensBeforePbrt = CameraLens{ m_Camera->GetFOV(), m_Camera->GetNearPlane(), m_Camera->GetFarPlane() };

    const float aspect = static_cast<float>(m_Config.width) / static_cast<float>(m_Config.height);
    // Far enough to still see the whole scene after zooming out
    const float reach = glm::length(camera.eye - m_Model->GetCenter()) + m_Model->GetBoundingSphereRadius();
    const float farPlane = std::max(100.0f, 10.0f * reach);
    m_Camera->SetPerspective(camera.fov, aspect, 0.1f, farPlane);

    // Keep the view of the file, and orbit around the point on its line of sight that is closest to the model's center
    const glm::vec3 direction = glm::normalize(camera.look - camera.eye);
    float distance = glm::dot(m_Model->GetCenter() - camera.eye, direction);
    if (distance < 0.1f * m_Model->GetBoundingSphereRadius()) distance = glm::length(camera.look - camera.eye);
    const glm::vec3 orbitCenter = camera.eye + distance * direction;
    m_Camera->SetPosition(camera.eye);
    m_Camera->SetOrbitTarget(orbitCenter);
    m_Camera->LookAt(orbitCenter, camera.up);
}

void Application::RestoreCameraLens() {
    if (!m_LensBeforePbrt) return;
    const float aspect = static_cast<float>(m_Config.width) / static_cast<float>(m_Config.height);
    m_Camera->SetPerspective(m_LensBeforePbrt->fov, aspect,
                             m_LensBeforePbrt->nearPlane, m_LensBeforePbrt->farPlane);
    m_LensBeforePbrt.reset();
}

void Application::LoadPbrtEnvironment(const PbrtLoadResult& scene) {
    if (scene.envMapPath.empty()) return;

    std::string extension = std::filesystem::path(scene.envMapPath).extension().string();
    std::transform(extension.begin(), extension.end(), extension.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

    utils::HDRImageData image;
    if (extension == ".pfm") {
        image = utils::LoadPFMImage(scene.envMapPath);
    }
    if (!image.pixels) {
        METAGFX_WARN << "Environment map not loaded (only .pfm is supported): " << scene.envMapPath;
        return;
    }

    const size_t valueCount = static_cast<size_t>(image.width) * image.height * image.channels;
    for (size_t i = 0; i < valueCount; ++i) image.pixels[i] *= scene.envMapScale;

    const glm::mat3 worldToLight = glm::inverse(scene.envMapToWorld);
    auto skybox      = utils::CreateEnvironmentCubemap(m_Device.get(), image, worldToLight, 256);
    auto irradiance  = utils::ComputeIrradianceCubemap(m_Device.get(), image, worldToLight, 32);
    auto prefiltered = utils::ComputePrefilteredCubemap(m_Device.get(), image, worldToLight, 128);
    m_SkyColor       = utils::AverageEnvironmentColor(image);
    m_HasSkyAmbient  = true;
    m_SkyLight       = MakeSkyLight(image, worldToLight);
    utils::FreeHDRImage(image);

    if (!skybox || !irradiance || !prefiltered) {
        METAGFX_ERROR << "Failed to create environment maps from " << scene.envMapPath;
        return;
    }

    m_Device->WaitIdle();
    m_EnvironmentMap = std::move(skybox);
    m_IrradianceMap  = std::move(irradiance);
    m_PrefilteredMap = std::move(prefiltered);
    RecreateSkyboxDescriptorSets();

    // IBL stays off by default: the scene's own lights provide the direct illumination
    m_ShowSkybox = true;
    m_SkyboxLOD  = 0.0f;
    METAGFX_INFO << "PBRT environment loaded, average color (" << m_SkyColor.r << ", "
                 << m_SkyColor.g << ", " << m_SkyColor.b << ")";
}

} // namespace metagfx
