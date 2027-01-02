// ============================================================================
// src/app/main.cpp
// ============================================================================
#include "Application.h"
#include "metagfx/core/Logger.h"
#include "metagfx/core/Platform.h"
#include "metagfx/rhi/Types.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>

namespace {

// Config file path (in current directory)
const char* CONFIG_FILE = "metagfx.cfg";

metagfx::rhi::GraphicsAPI LoadBackendPreference() {
    // Default to Vulkan, if it is part of the build
#if defined(METAGFX_USE_VULKAN)
    metagfx::rhi::GraphicsAPI api = metagfx::rhi::GraphicsAPI::Vulkan;
#elif defined(METAGFX_USE_METAL)
    metagfx::rhi::GraphicsAPI api = metagfx::rhi::GraphicsAPI::Metal;
#else
    metagfx::rhi::GraphicsAPI api = metagfx::rhi::GraphicsAPI::WebGPU;
#endif

    std::ifstream file(CONFIG_FILE);
    if (file.is_open()) {
        std::string line;
        while (std::getline(file, line)) {
            if (line.find("backend=") == 0) {
                std::string backend = line.substr(8);
                if (backend == "Vulkan") {
                    api = metagfx::rhi::GraphicsAPI::Vulkan;
                } else if (backend == "Metal") {
                    api = metagfx::rhi::GraphicsAPI::Metal;
                } else if (backend == "Direct3D12") {
                    api = metagfx::rhi::GraphicsAPI::Direct3D12;
                } else if (backend == "WebGPU") {
                    api = metagfx::rhi::GraphicsAPI::WebGPU;
                }
                METAGFX_INFO << "Loaded backend preference from config: " << backend;
                break;
            }
        }
        file.close();
    }

    return api;
}

const char* USAGE =
    "Usage: MetaGFX [options]\n"
    "  --backend vulkan|metal|webgpu   Instead of the one used last\n"
    "  --scene <file>                  Model or PBRT scene to show first\n"
    "  --size <width>x<height>         Of the window\n"
    "  --shadows maps|traced|both      both: side by side\n"
    "  --rays 0|1|4|16                 Traced shadow rays per light, 0 = hard edges\n"
    "  --view <mode>                   Ray-traced view: colors, normals, distance, meshes, instances, albedo,\n"
    "                                  roughness, metallic or path. Screenshots of path have 64 samples per pixel\n"
    "  --ray-tracing compute|hardware  Instead of hardware where the device has it\n"
    "  --screenshot <file.png>         Saves an image without the UI and exits\n"
    "  --path-trace <samples>          Path-traced screenshot. Name it .pfm to save HDR colors\n"
    "  --cpu                           Path tracer: on the CPU, as the reference for the GPU\n"
    "  --exact-glass                   Path tracer: glass also bends the light of lamps. Much noisier\n";

// Returns false if there is something wrong with them
bool ParseArguments(int argc, char* argv[], metagfx::ApplicationConfig& config) {
    using metagfx::rhi::GraphicsAPI;
    using Shadows = metagfx::ApplicationConfig::Shadows;

    for (int i = 1; i < argc; ++i) {
        const std::string option = argv[i];
        if (option == "--exact-glass") {
            config.exactGlass = true;
            continue;
        }
        if (option == "--cpu") {
            config.pathTraceOnCPU = true;
            continue;
        }
        if (i + 1 == argc) return false;  // All others need a value
        const std::string value = argv[++i];

        if (option == "--backend") {
            if (value == "vulkan") config.graphicsAPI = GraphicsAPI::Vulkan;
            else if (value == "metal") config.graphicsAPI = GraphicsAPI::Metal;
            else if (value == "webgpu") config.graphicsAPI = GraphicsAPI::WebGPU;
            else return false;
        } else if (option == "--scene") {
            config.scene = value;
        } else if (option == "--size") {
            unsigned width = 0, height = 0;
            if (std::sscanf(value.c_str(), "%ux%u", &width, &height) != 2 || width == 0 || height == 0) return false;
            config.width = width;
            config.height = height;
        } else if (option == "--shadows") {
            if (value == "maps") config.shadows = Shadows::Maps;
            else if (value == "traced") config.shadows = Shadows::Traced;
            else if (value == "both") config.shadows = Shadows::Both;
            else return false;
        } else if (option == "--rays") {
            if (value != "0" && value != "1" && value != "4" && value != "16") return false;
            config.shadowRays = std::atoi(value.c_str());
        } else if (option == "--view") {
            // In the order of RayTracingViewMode
            const char* modes[] = { "colors", "normals", "distance", "meshes", "instances", "albedo", "roughness", "metallic", "path" };
            const auto mode = std::find(std::begin(modes), std::end(modes), value);
            if (mode == std::end(modes)) return false;
            config.view = static_cast<metagfx::RayTracingViewMode>(mode - std::begin(modes));
        } else if (option == "--ray-tracing") {
            if (value == "compute") config.rayTracing = metagfx::rhi::RayTracingSupport::Compute;
            else if (value == "hardware") config.rayTracing = metagfx::rhi::RayTracingSupport::Hardware;
            else return false;
        } else if (option == "--screenshot") {
            config.screenshot = value;
        } else if (option == "--path-trace") {
            const int samples = std::atoi(value.c_str());
            if (samples <= 0) return false;
            config.pathTracedSamples = static_cast<metagfx::uint32>(samples);
        } else {
            return false;
        }
    }
    return config.pathTracedSamples == 0 || !config.screenshot.empty();
}

} // anonymous namespace

int main(int argc, char* argv[]) {
    // Initialize logger
    metagfx::Logger::Init();

    metagfx::ApplicationConfig config;
    config.graphicsAPI = LoadBackendPreference();
    if (!ParseArguments(argc, argv, config)) {
        std::fputs(USAGE, stderr);
        return 2;
    }

    METAGFX_INFO << "===========================================";
    METAGFX_INFO << "  MetaGFX - A backend-agnostic physically-based renderer";
    METAGFX_INFO << "  Version: 0.1.0";
    METAGFX_INFO << "  Platform: " << metagfx::PlatformUtils::GetPlatformName();
    METAGFX_INFO << "===========================================";

    int exitCode = 0;
    {
        metagfx::Application app(config);
        app.Run();
        exitCode = app.GetExitCode();
    }

    METAGFX_INFO << "Application terminated successfully";

    return exitCode;
}
