// ============================================================================
// src/app/ApplicationEnvironment.cpp
//
// Sky of PBRT scenes: skybox, image-based lighting maps and flat ambient color.
// Leaving such a scene restores the default environment and view settings.
// ============================================================================
#include "Application.h"
#include "metagfx/core/Logger.h"
#include "metagfx/rhi/GraphicsDevice.h"
#include "metagfx/rhi/Texture.h"
#include "metagfx/scene/pbrt/PbrtLoader.h"
#include "metagfx/utils/TextureUtils.h"

#include <algorithm>
#include <cctype>
#include <filesystem>

namespace metagfx {

void Application::RestoreDefaultEnvironment() {
    m_HasSkyAmbient = false;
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
