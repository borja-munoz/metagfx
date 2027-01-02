// ============================================================================
// include/metagfx/utils/TextureUtils.h
// ============================================================================
#pragma once

#include "metagfx/core/Types.h"
#include "metagfx/rhi/GraphicsDevice.h"
#include "metagfx/rhi/Texture.h"
#include <glm/glm.hpp>
#include <string>

namespace metagfx {
namespace utils {

struct ImageData {
    uint8* pixels = nullptr;
    uint32 width = 0;
    uint32 height = 0;
    uint32 channels = 0;
};

struct HDRImageData {
    float* pixels = nullptr;
    uint32 width = 0;
    uint32 height = 0;
    uint32 channels = 0;
};

// Load image using stb_image
// desiredChannels: Number of channels to force (0 = use image's channels, 4 = force RGBA)
ImageData LoadImage(const std::string& filepath, int desiredChannels = 4);

// Load HDR image using stb_image (floating-point format for .hdr files)
// desiredChannels: Number of channels to force (0 = use image's channels, 4 = force RGBA)
HDRImageData LoadHDRImage(const std::string& filepath, int desiredChannels = 4);

// Load image from memory buffer (for embedded textures)
ImageData LoadImageFromMemory(const uint8* buffer, uint32 bufferSize, int desiredChannels = 4);

// Free stb_image data
void FreeImage(ImageData& data);

// Free stb_image HDR data
void FreeHDRImage(HDRImageData& data);

// Create texture from image data (loads to GPU)
Ref<rhi::Texture> CreateTextureFromImage(
    rhi::GraphicsDevice* device,
    const ImageData& imageData,
    rhi::Format format = rhi::Format::R8G8B8A8_SRGB
);

// Create texture from HDR image data (floating-point format)
Ref<rhi::Texture> CreateTextureFromHDRImage(
    rhi::GraphicsDevice* device,
    const HDRImageData& imageData,
    rhi::Format format = rhi::Format::R16G16B16A16_SFLOAT
);

// Convenience: load file and create texture
Ref<rhi::Texture> LoadTexture(
    rhi::GraphicsDevice* device,
    const std::string& filepath
);

// Convenience: load HDR file and create HDR texture
Ref<rhi::Texture> LoadHDRTexture(
    rhi::GraphicsDevice* device,
    const std::string& filepath
);

// DDS 2D texture loading (for IBL BRDF LUT)
// Supports 2D textures in DDS format with float16/float32 formats
Ref<rhi::Texture> LoadDDS2DTexture(
    rhi::GraphicsDevice* device,
    const std::string& filepath
);

// DDS cubemap loading (for IBL pre-baked textures)
// Supports cubemaps with mipmap chains in DDS format
Ref<rhi::Texture> LoadDDSCubemap(
    rhi::GraphicsDevice* device,
    const std::string& filepath
);

// The colors of a cubemap on the CPU
struct CubemapPixels {
    uint32 size = 0;  // Width and height of a face, 0 if it could not be read
    std::vector<glm::vec3> colors;  // Face by face, in the order of the GPU

    glm::vec3 Sample(const glm::vec3& direction) const;
};
CubemapPixels LoadDDSCubemapPixels(const std::string& filepath);  // Only 16-bit floats

// Load a PFM (Portable Float Map) image as RGBA float data.
// Supports color PFM ("PF") only. Free with FreeHDRImage().
HDRImageData LoadPFMImage(const std::string& filepath);

// Saves width * height RGB colors, first row first. Returns false if the file cannot be written.
bool SavePFMImage(const std::string& filepath, const float* rgb, uint32 width, uint32 height);

// Environment maps from an HDR image. Square images use PBRT v4's equal-area octahedral
// layout, with worldToLight rotating world directions into the light's space. Other images
// are equirectangular with +Y up, and worldToLight is ignored.
// All results are RGBA16F cubemaps, which every backend can filter.

// For the skybox
Ref<rhi::Texture> CreateEnvironmentCubemap(
    rhi::GraphicsDevice* device,
    const HDRImageData& image,
    const glm::mat3& worldToLight,
    uint32 faceSize = 256
);

// Diffuse IBL: irradiance (cosine-weighted integral of radiance) for each normal
Ref<rhi::Texture> ComputeIrradianceCubemap(
    rhi::GraphicsDevice* device,
    const HDRImageData& image,
    const glm::mat3& worldToLight,
    uint32 faceSize = 32
);

// Specular IBL: radiance filtered with the GGX lobe, one roughness step per mip.
// Has 6 mips to match MAX_REFLECTION_LOD in model.frag.
Ref<rhi::Texture> ComputePrefilteredCubemap(
    rhi::GraphicsDevice* device,
    const HDRImageData& image,
    const glm::mat3& worldToLight,
    uint32 faceSize = 128
);

// Color from a direction, bilinear
glm::vec3 SampleEnvironment(const HDRImageData& image, const glm::mat3& worldToLight, const glm::vec3& direction);

// Average color of an environment map over the whole sphere, for flat ambient lighting.
// Very bright texels (a sun disk) are capped so they do not dominate the result.
// Square maps are treated as PBRT v4's equal-area layout, others as equirectangular.
glm::vec3 AverageEnvironmentColor(const HDRImageData& image);

} // namespace utils
} // namespace metagfx
