// ============================================================================
// src/utils/TextureUtils.cpp
// ============================================================================
#include "metagfx/utils/TextureUtils.h"
#include "metagfx/core/Logger.h"

#define STB_IMAGE_IMPLEMENTATION
#include "stb/stb_image.h"

#include <fstream>
#include <sstream>
#include <cstring>
#include <cmath>
#include <algorithm>
#include <optional>
#include <glm/glm.hpp>
#include <glm/gtc/packing.hpp>
#include <glm/gtc/type_ptr.hpp>

namespace metagfx {
namespace utils {

// ============================================================================
// DDS File Format Structures
// ============================================================================

#pragma pack(push, 1)

struct DDSPixelFormat {
    uint32 size;
    uint32 flags;
    uint32 fourCC;
    uint32 RGBBitCount;
    uint32 RBitMask;
    uint32 GBitMask;
    uint32 BBitMask;
    uint32 ABitMask;
};

struct DDSHeader {
    uint32 size;
    uint32 flags;
    uint32 height;
    uint32 width;
    uint32 pitchOrLinearSize;
    uint32 depth;
    uint32 mipMapCount;
    uint32 reserved1[11];
    DDSPixelFormat ddspf;
    uint32 caps;
    uint32 caps2;
    uint32 caps3;
    uint32 caps4;
    uint32 reserved2;
};

struct DDSHeaderDXT10 {
    uint32 dxgiFormat;
    uint32 resourceDimension;
    uint32 miscFlag;
    uint32 arraySize;
    uint32 miscFlags2;
};

#pragma pack(pop)

// DDS constants
constexpr uint32 DDS_MAGIC = 0x20534444; // "DDS "
constexpr uint32 DDSD_CAPS = 0x1;
constexpr uint32 DDSD_HEIGHT = 0x2;
constexpr uint32 DDSD_WIDTH = 0x4;
constexpr uint32 DDSD_PIXELFORMAT = 0x1000;
constexpr uint32 DDSD_MIPMAPCOUNT = 0x20000;
constexpr uint32 DDSCAPS_COMPLEX = 0x8;
constexpr uint32 DDSCAPS_TEXTURE = 0x1000;
constexpr uint32 DDSCAPS_MIPMAP = 0x400000;
constexpr uint32 DDSCAPS2_CUBEMAP = 0x200;
constexpr uint32 DDSCAPS2_CUBEMAP_POSITIVEX = 0x400;
constexpr uint32 DDSCAPS2_CUBEMAP_NEGATIVEX = 0x800;
constexpr uint32 DDSCAPS2_CUBEMAP_POSITIVEY = 0x1000;
constexpr uint32 DDSCAPS2_CUBEMAP_NEGATIVEY = 0x2000;
constexpr uint32 DDSCAPS2_CUBEMAP_POSITIVEZ = 0x4000;
constexpr uint32 DDSCAPS2_CUBEMAP_NEGATIVEZ = 0x8000;
constexpr uint32 DDSCAPS2_CUBEMAP_ALLFACES =
    DDSCAPS2_CUBEMAP_POSITIVEX | DDSCAPS2_CUBEMAP_NEGATIVEX |
    DDSCAPS2_CUBEMAP_POSITIVEY | DDSCAPS2_CUBEMAP_NEGATIVEY |
    DDSCAPS2_CUBEMAP_POSITIVEZ | DDSCAPS2_CUBEMAP_NEGATIVEZ;
constexpr uint32 DDPF_FOURCC = 0x4;
constexpr uint32 DDPF_RGB = 0x40;
constexpr uint32 DDPF_RGBA = 0x41;

// FourCC codes
constexpr uint32 FOURCC_DXT1 = 0x31545844; // "DXT1"
constexpr uint32 FOURCC_DXT3 = 0x33545844; // "DXT3"
constexpr uint32 FOURCC_DXT5 = 0x35545844; // "DXT5"
constexpr uint32 FOURCC_DX10 = 0x30315844; // "DX10"

// DXGI formats (DX10 header)
constexpr uint32 DXGI_FORMAT_R16G16B16A16_FLOAT = 10;
constexpr uint32 DXGI_FORMAT_R16G16_FLOAT = 34;
constexpr uint32 DXGI_FORMAT_R32G32B32A32_FLOAT = 2;

// ============================================================================
// DDS Helper Functions
// ============================================================================

ImageData LoadImage(const std::string& filepath, int desiredChannels) {
    ImageData data;

    int width, height, channels;
    data.pixels = stbi_load(filepath.c_str(), &width, &height, &channels, desiredChannels);

    if (!data.pixels) {
        METAGFX_ERROR << "Failed to load image: " << filepath << " - " << stbi_failure_reason();
        return data;
    }

    data.width = static_cast<uint32>(width);
    data.height = static_cast<uint32>(height);
    data.channels = desiredChannels > 0 ? static_cast<uint32>(desiredChannels) : static_cast<uint32>(channels);

    METAGFX_INFO << "Loaded image: " << filepath << " (" << data.width << "x" << data.height << ", " << data.channels << " channels)";

    return data;
}

ImageData LoadImageFromMemory(const uint8* buffer, uint32 bufferSize, int desiredChannels) {
    ImageData data;

    int width, height, channels;
    data.pixels = stbi_load_from_memory(buffer, static_cast<int>(bufferSize), &width, &height, &channels, desiredChannels);

    if (!data.pixels) {
        METAGFX_ERROR << "Failed to load image from memory - " << stbi_failure_reason();
        return data;
    }

    data.width = static_cast<uint32>(width);
    data.height = static_cast<uint32>(height);
    data.channels = desiredChannels > 0 ? static_cast<uint32>(desiredChannels) : static_cast<uint32>(channels);

    METAGFX_INFO << "Loaded embedded image from memory (" << data.width << "x" << data.height << ", " << data.channels << " channels)";

    return data;
}

HDRImageData LoadHDRImage(const std::string& filepath, int desiredChannels) {
    HDRImageData data;

    int width, height, channels;
    data.pixels = stbi_loadf(filepath.c_str(), &width, &height, &channels, desiredChannels);

    if (!data.pixels) {
        METAGFX_ERROR << "Failed to load HDR image: " << filepath << " - " << stbi_failure_reason();
        return data;
    }

    data.width = static_cast<uint32>(width);
    data.height = static_cast<uint32>(height);
    data.channels = desiredChannels > 0 ? static_cast<uint32>(desiredChannels) : static_cast<uint32>(channels);

    METAGFX_INFO << "Loaded HDR image: " << filepath << " (" << data.width << "x" << data.height << ", " << data.channels << " channels)";

    return data;
}

void FreeImage(ImageData& data) {
    if (data.pixels) {
        stbi_image_free(data.pixels);
        data.pixels = nullptr;
        data.width = 0;
        data.height = 0;
        data.channels = 0;
    }
}

void FreeHDRImage(HDRImageData& data) {
    if (data.pixels) {
        stbi_image_free(data.pixels);
        data.pixels = nullptr;
        data.width = 0;
        data.height = 0;
        data.channels = 0;
    }
}

Ref<rhi::Texture> CreateTextureFromImage(
    rhi::GraphicsDevice* device,
    const ImageData& imageData,
    rhi::Format format
) {
    if (!imageData.pixels) {
        METAGFX_ERROR << "Cannot create texture from empty image data";
        return nullptr;
    }

    // Create texture descriptor
    rhi::TextureDesc desc;
    desc.width = imageData.width;
    desc.height = imageData.height;
    desc.format = format;
    desc.usage = rhi::TextureUsage::Sampled;

    // Create texture
    auto texture = device->CreateTexture(desc);

    // Upload pixel data
    uint64 imageSize = static_cast<uint64>(imageData.width) * imageData.height * imageData.channels;
    texture->UploadData(imageData.pixels, imageSize);

    return texture;
}

Ref<rhi::Texture> CreateTextureFromHDRImage(
    rhi::GraphicsDevice* device,
    const HDRImageData& imageData,
    rhi::Format format
) {
    if (!imageData.pixels) {
        METAGFX_ERROR << "Cannot create texture from empty HDR image data";
        return nullptr;
    }

    // Create texture descriptor
    rhi::TextureDesc desc;
    desc.width = imageData.width;
    desc.height = imageData.height;
    desc.format = format;
    desc.usage = rhi::TextureUsage::Sampled;

    // Create texture
    auto texture = device->CreateTexture(desc);

    // Upload pixel data (float data: 4 bytes per component)
    uint64 imageSize = static_cast<uint64>(imageData.width) * imageData.height * imageData.channels * sizeof(float);
    texture->UploadData(imageData.pixels, imageSize);

    return texture;
}

Ref<rhi::Texture> LoadTexture(
    rhi::GraphicsDevice* device,
    const std::string& filepath
) {
    // Load image data
    ImageData imageData = LoadImage(filepath, 4); // Force RGBA

    if (!imageData.pixels) {
        METAGFX_ERROR << "Failed to load texture from: " << filepath;
        return nullptr;
    }

    // Create texture from image data
    auto texture = CreateTextureFromImage(device, imageData, rhi::Format::R8G8B8A8_SRGB);

    // Free image data
    FreeImage(imageData);

    return texture;
}

Ref<rhi::Texture> LoadHDRTexture(
    rhi::GraphicsDevice* device,
    const std::string& filepath
) {
    // Load HDR image data
    HDRImageData imageData = LoadHDRImage(filepath, 4); // Force RGBA

    if (!imageData.pixels) {
        METAGFX_ERROR << "Failed to load HDR texture from: " << filepath;
        return nullptr;
    }

    // Create texture from HDR image data
    auto texture = CreateTextureFromHDRImage(device, imageData, rhi::Format::R16G16B16A16_SFLOAT);

    // Free HDR image data
    FreeHDRImage(imageData);

    return texture;
}

Ref<rhi::Texture> LoadDDS2DTexture(
    rhi::GraphicsDevice* device,
    const std::string& filepath
) {
    // Open file
    std::ifstream file(filepath, std::ios::binary);
    if (!file.is_open()) {
        METAGFX_ERROR << "Failed to open DDS file: " << filepath;
        return nullptr;
    }

    // Read magic number
    uint32 magic;
    file.read(reinterpret_cast<char*>(&magic), sizeof(magic));
    if (magic != DDS_MAGIC) {
        METAGFX_ERROR << "Invalid DDS file (bad magic number): " << filepath;
        return nullptr;
    }

    // Read DDS header
    DDSHeader header;
    file.read(reinterpret_cast<char*>(&header), sizeof(header));

    if (header.size != 124) {
        METAGFX_ERROR << "Invalid DDS header size: " << filepath;
        return nullptr;
    }

    // Check if this is a 2D texture (not a cubemap)
    bool isCubemap = (header.caps2 & DDSCAPS2_CUBEMAP) != 0;
    if (isCubemap) {
        METAGFX_ERROR << "DDS file is a cubemap, not a 2D texture: " << filepath;
        return nullptr;
    }

    // Determine format
    rhi::Format format = rhi::Format::R8G8B8A8_UNORM;
    uint32 bytesPerPixel = 4;
    bool isDXT10 = false;

    if (header.ddspf.flags & DDPF_FOURCC) {
        if (header.ddspf.fourCC == FOURCC_DX10) {
            // DX10 extended header
            DDSHeaderDXT10 dx10Header;
            file.read(reinterpret_cast<char*>(&dx10Header), sizeof(dx10Header));
            isDXT10 = true;

            // Map DXGI format to our format
            if (dx10Header.dxgiFormat == DXGI_FORMAT_R16G16B16A16_FLOAT) {
                format = rhi::Format::R16G16B16A16_SFLOAT;
                bytesPerPixel = 8; // 4 channels * 2 bytes (float16)
            } else if (dx10Header.dxgiFormat == DXGI_FORMAT_R16G16_FLOAT) {
                format = rhi::Format::R16G16_SFLOAT;
                bytesPerPixel = 4; // 2 channels * 2 bytes (float16)
            } else if (dx10Header.dxgiFormat == DXGI_FORMAT_R32G32B32A32_FLOAT) {
                format = rhi::Format::R32G32B32A32_SFLOAT;
                bytesPerPixel = 16; // 4 channels * 4 bytes (float32)
            } else {
                METAGFX_ERROR << "Unsupported DXGI format in DDS file: " << dx10Header.dxgiFormat;
                return nullptr;
            }
        } else {
            METAGFX_ERROR << "Compressed DDS formats (DXT1/3/5) not yet supported";
            return nullptr;
        }
    } else if (header.ddspf.flags & DDPF_RGB) {
        // Uncompressed RGB/RGBA
        if (header.ddspf.RGBBitCount == 32) {
            format = rhi::Format::R8G8B8A8_UNORM;
            bytesPerPixel = 4;
        } else {
            METAGFX_ERROR << "Unsupported RGB bit count: " << header.ddspf.RGBBitCount;
            return nullptr;
        }
    }

    // Get dimensions and mip levels
    uint32 width = header.width;
    uint32 height = header.height;
    uint32 mipLevels = (header.flags & DDSD_MIPMAPCOUNT) ? header.mipMapCount : 1;

    METAGFX_INFO << "Loading DDS 2D texture: " << filepath;
    METAGFX_INFO << "  Dimensions: " << width << "x" << height;
    METAGFX_INFO << "  Mip levels: " << mipLevels;
    METAGFX_INFO << "  Format: " << static_cast<int>(format);

    // Calculate total data size
    uint64 totalSize = 0;
    for (uint32 mip = 0; mip < mipLevels; ++mip) {
        uint32 mipWidth = std::max(1u, width >> mip);
        uint32 mipHeight = std::max(1u, height >> mip);
        uint64 mipSize = static_cast<uint64>(mipWidth) * mipHeight * bytesPerPixel;
        totalSize += mipSize;
    }

    // Allocate buffer for all data
    std::vector<uint8> imageData(totalSize);
    file.read(reinterpret_cast<char*>(imageData.data()), totalSize);

    if (!file) {
        METAGFX_ERROR << "Failed to read DDS texture data from: " << filepath;
        return nullptr;
    }

    file.close();

    // Create texture descriptor
    rhi::TextureDesc desc;
    desc.type = rhi::TextureType::Texture2D;
    desc.width = width;
    desc.height = height;
    desc.mipLevels = mipLevels;
    desc.arrayLayers = 1;
    desc.format = format;
    desc.usage = rhi::TextureUsage::Sampled;

    // Create texture
    auto texture = device->CreateTexture(desc);

    // Upload data
    texture->UploadData(imageData.data(), totalSize);

    METAGFX_INFO << "Successfully loaded DDS 2D texture: " << filepath;

    return texture;
}

namespace {

struct DDSCubemap {
    uint32 width, height, mipLevels;
    rhi::Format format;
    std::vector<uint8> data;  // Every face with its mip levels
};

std::optional<DDSCubemap> ReadDDSCubemap(const std::string& filepath) {
    // Open file
    std::ifstream file(filepath, std::ios::binary);
    if (!file.is_open()) {
        METAGFX_ERROR << "Failed to open DDS file: " << filepath;
        return std::nullopt;
    }

    // Read magic number
    uint32 magic;
    file.read(reinterpret_cast<char*>(&magic), sizeof(magic));
    if (magic != DDS_MAGIC) {
        METAGFX_ERROR << "Invalid DDS file (bad magic number): " << filepath;
        return std::nullopt;
    }

    // Read DDS header
    DDSHeader header;
    file.read(reinterpret_cast<char*>(&header), sizeof(header));

    if (header.size != 124) {
        METAGFX_ERROR << "Invalid DDS header size: " << filepath;
        return std::nullopt;
    }

    // Check if this is a cubemap
    bool isCubemap = (header.caps2 & DDSCAPS2_CUBEMAP) != 0;
    if (!isCubemap) {
        METAGFX_ERROR << "DDS file is not a cubemap: " << filepath;
        return std::nullopt;
    }

    // Verify all 6 faces are present
    if ((header.caps2 & DDSCAPS2_CUBEMAP_ALLFACES) != DDSCAPS2_CUBEMAP_ALLFACES) {
        METAGFX_ERROR << "DDS cubemap does not contain all 6 faces: " << filepath;
        return std::nullopt;
    }

    // Determine format
    rhi::Format format = rhi::Format::R8G8B8A8_UNORM;
    uint32 bytesPerPixel = 4;
    bool isDXT10 = false;

    if (header.ddspf.flags & DDPF_FOURCC) {
        if (header.ddspf.fourCC == FOURCC_DX10) {
            // DX10 extended header
            DDSHeaderDXT10 dx10Header;
            file.read(reinterpret_cast<char*>(&dx10Header), sizeof(dx10Header));
            isDXT10 = true;

            // Map DXGI format to our format
            if (dx10Header.dxgiFormat == DXGI_FORMAT_R16G16B16A16_FLOAT) {
                format = rhi::Format::R16G16B16A16_SFLOAT;
                bytesPerPixel = 8; // 4 channels * 2 bytes (float16)
            } else if (dx10Header.dxgiFormat == DXGI_FORMAT_R32G32B32A32_FLOAT) {
                format = rhi::Format::R32G32B32A32_SFLOAT;
                bytesPerPixel = 16; // 4 channels * 4 bytes (float32)
            } else {
                METAGFX_ERROR << "Unsupported DXGI format in DDS file: " << dx10Header.dxgiFormat;
                return std::nullopt;
            }
        } else {
            METAGFX_ERROR << "Compressed DDS formats (DXT1/3/5) not yet supported for cubemaps";
            return std::nullopt;
        }
    } else if (header.ddspf.flags & DDPF_RGB) {
        // Uncompressed RGB/RGBA
        if (header.ddspf.RGBBitCount == 32) {
            format = rhi::Format::R8G8B8A8_UNORM;
            bytesPerPixel = 4;
        } else {
            METAGFX_ERROR << "Unsupported RGB bit count: " << header.ddspf.RGBBitCount;
            return std::nullopt;
        }
    }

    // Get dimensions and mip levels
    uint32 width = header.width;
    uint32 height = header.height;
    uint32 mipLevels = (header.flags & DDSD_MIPMAPCOUNT) ? header.mipMapCount : 1;

    METAGFX_INFO << "Loading DDS cubemap: " << filepath;
    METAGFX_INFO << "  Dimensions: " << width << "x" << height;
    METAGFX_INFO << "  Mip levels: " << mipLevels;
    METAGFX_INFO << "  Format: " << static_cast<int>(format);

    // Calculate total data size
    uint64 totalSize = 0;
    for (uint32 mip = 0; mip < mipLevels; ++mip) {
        uint32 mipWidth = std::max(1u, width >> mip);
        uint32 mipHeight = std::max(1u, height >> mip);
        uint64 mipSize = static_cast<uint64>(mipWidth) * mipHeight * bytesPerPixel;
        totalSize += mipSize * 6; // 6 faces
    }

    // Allocate buffer for all data
    std::vector<uint8> imageData(totalSize);
    file.read(reinterpret_cast<char*>(imageData.data()), totalSize);

    if (!file) {
        METAGFX_ERROR << "Failed to read DDS cubemap data from: " << filepath;
        return std::nullopt;
    }

    file.close();

    // Very bright texels (the sun) can overflow to infinity, which spreads when filtered
    if (format == rhi::Format::R16G16B16A16_SFLOAT) {
        uint16_t value;
        for (uint64 i = 0; i + 1 < totalSize; i += sizeof(value)) {
            memcpy(&value, &imageData[i], sizeof(value));
            if ((value & 0x7C00u) == 0x7C00u) {
                value = 0x7BFFu;  // Largest finite half
                memcpy(&imageData[i], &value, sizeof(value));
            }
        }
    }

    return DDSCubemap{ width, height, mipLevels, format, std::move(imageData) };
}

} // namespace

Ref<rhi::Texture> LoadDDSCubemap(
    rhi::GraphicsDevice* device,
    const std::string& filepath
) {
    const std::optional<DDSCubemap> cubemap = ReadDDSCubemap(filepath);
    if (!cubemap) return nullptr;

    // Create texture descriptor
    rhi::TextureDesc desc;
    desc.type = rhi::TextureType::TextureCube;
    desc.width = cubemap->width;
    desc.height = cubemap->height;
    desc.mipLevels = cubemap->mipLevels;
    desc.arrayLayers = 6; // Cubemap has 6 faces
    desc.format = cubemap->format;
    desc.usage = rhi::TextureUsage::Sampled;

    // Create texture
    auto texture = device->CreateTexture(desc);

    // Upload data
    texture->UploadData(cubemap->data.data(), cubemap->data.size());

    METAGFX_INFO << "Successfully loaded DDS cubemap: " << filepath;

    return texture;
}

CubemapPixels LoadDDSCubemapPixels(const std::string& filepath) {
    const std::optional<DDSCubemap> cubemap = ReadDDSCubemap(filepath);
    if (!cubemap) return {};
    if (cubemap->format != rhi::Format::R16G16B16A16_SFLOAT || cubemap->width != cubemap->height) {
        METAGFX_ERROR << "Only square DDS cubemaps with 16-bit floats can be read: " << filepath;
        return {};
    }
    CubemapPixels result;
    result.size = cubemap->width;
    const size_t texels = static_cast<size_t>(result.size) * result.size;
    const size_t faceSize = cubemap->data.size() / 6;  // With the mip levels, which are left out
    result.colors.resize(6 * texels);
    for (size_t face = 0; face < 6; ++face) {
        for (size_t i = 0; i < texels; ++i) {
            glm::uint64 packed;
            std::memcpy(&packed, &cubemap->data[face * faceSize + 8 * i], sizeof(packed));
            result.colors[face * texels + i] = glm::vec3(glm::unpackHalf4x16(packed));
        }
    }
    return result;
}

// Chooses the face and the place on it as the GPU does. Does not filter across edges.
glm::vec3 CubemapPixels::Sample(const glm::vec3& d) const {
    const glm::vec3 length = glm::abs(d);
    size_t face;
    glm::vec2 place;
    float largest;
    if (length.x >= length.y && length.x >= length.z) {
        face = d.x > 0.0f ? 0 : 1;
        place = { d.x > 0.0f ? -d.z : d.z, -d.y };
        largest = length.x;
    } else if (length.y >= length.z) {
        face = d.y > 0.0f ? 2 : 3;
        place = { d.x, d.y > 0.0f ? d.z : -d.z };
        largest = length.y;
    } else {
        face = d.z > 0.0f ? 4 : 5;
        place = { d.z > 0.0f ? d.x : -d.x, -d.y };
        largest = length.z;
    }
    const float last = static_cast<float>(size - 1);
    const glm::vec2 position = glm::clamp((0.5f * place / largest + 0.5f) * static_cast<float>(size) - 0.5f, 0.0f, last);
    const glm::uvec2 corner(position), next = glm::min(corner + 1u, size - 1u);
    const glm::vec2 weight = position - glm::vec2(corner);
    const auto texel = [&](uint32 x, uint32 y) { return colors[(face * size + y) * size + x]; };
    return glm::mix(glm::mix(texel(corner.x, corner.y), texel(next.x, corner.y), weight.x),
                    glm::mix(texel(corner.x, next.y), texel(next.x, next.y), weight.x), weight.y);
}

// ============================================================================
// PFM + Equirectangular-to-Cubemap
// ============================================================================

HDRImageData LoadPFMImage(const std::string& filepath) {
    HDRImageData data;
    std::ifstream file(filepath, std::ios::binary);
    if (!file.is_open()) {
        METAGFX_ERROR << "Failed to open PFM file: " << filepath;
        return data;
    }

    // Parse header (3 text lines)
    std::string magic, dims, scaleStr;
    std::getline(file, magic);
    std::getline(file, dims);
    std::getline(file, scaleStr);

    // Strip carriage returns (Windows line endings)
    auto strip = [](std::string& s) {
        while (!s.empty() && (s.back() == '\r' || s.back() == '\n')) s.pop_back();
    };
    strip(magic); strip(dims); strip(scaleStr);

    if (magic != "PF") {
        METAGFX_ERROR << "Unsupported PFM type '" << magic << "' (only color 'PF' supported): " << filepath;
        return data;
    }

    int width = 0, height = 0;
    std::istringstream dimStream(dims);
    dimStream >> width >> height;
    if (width <= 0 || height <= 0) {
        METAGFX_ERROR << "Invalid PFM dimensions in: " << filepath;
        return data;
    }

    // PFM stores rows bottom-to-top; negative scale = little-endian (native on x86)
    int numPixels = width * height;
    std::vector<float> rawRGB(static_cast<size_t>(numPixels) * 3);
    file.read(reinterpret_cast<char*>(rawRGB.data()),
              static_cast<std::streamsize>(numPixels) * 3 * static_cast<std::streamsize>(sizeof(float)));
    if (!file) {
        METAGFX_ERROR << "Failed to read PFM pixel data from: " << filepath;
        return data;
    }

    // Allocate RGBA float output (compatible with stbi_image_free / free())
    float* pixels = static_cast<float*>(malloc(static_cast<size_t>(numPixels) * 4 * sizeof(float)));
    if (!pixels) { METAGFX_ERROR << "Out of memory loading PFM"; return data; }

    // Flip vertically (PFM is bottom-to-top → top-to-bottom for GPU)
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            int src = ((height - 1 - y) * width + x) * 3;
            int dst = (y * width + x) * 4;
            pixels[dst + 0] = rawRGB[static_cast<size_t>(src + 0)];
            pixels[dst + 1] = rawRGB[static_cast<size_t>(src + 1)];
            pixels[dst + 2] = rawRGB[static_cast<size_t>(src + 2)];
            pixels[dst + 3] = 1.0f;
        }
    }

    data.pixels   = pixels;
    data.width    = static_cast<uint32>(width);
    data.height   = static_cast<uint32>(height);
    data.channels = 4;
    METAGFX_INFO << "Loaded PFM: " << filepath << " (" << width << "x" << height << ")";
    return data;
}

bool SavePFMImage(const std::string& filepath, const float* rgb, uint32 width, uint32 height) {
    std::ofstream file(filepath, std::ios::binary);
    file << "PF\n" << width << " " << height << "\n-1.0\n";  // Little-endian
    for (uint32 row = height; row > 0; --row) {  // From bottom to top
        file.write(reinterpret_cast<const char*>(rgb + static_cast<size_t>(row - 1) * width * 3),
                   static_cast<std::streamsize>(width) * 3 * static_cast<std::streamsize>(sizeof(float)));
    }
    file.close();
    return file.good();
}

namespace {

// Convert IEEE 754 float32 to float16 (round towards zero, clamp to ±inf).
static uint16_t FloatToHalf(float f) {
    uint32_t x;
    memcpy(&x, &f, sizeof(x));
    uint32_t sign     = (x >> 31) & 1u;
    int32_t  exp32    = static_cast<int32_t>((x >> 23) & 0xFFu) - 127;
    uint32_t mantissa = x & 0x7FFFFFu;
    if (exp32 >= 16)  return static_cast<uint16_t>((sign << 15) | 0x7C00u);  // overflow → ±inf
    if (exp32 < -14)  return static_cast<uint16_t>(sign << 15);              // underflow → ±0
    int32_t exp16 = exp32 + 15;
    return static_cast<uint16_t>((sign << 15) | (static_cast<uint32_t>(exp16) << 10) | (mantissa >> 13));
}

// Sample equirectangular RGBA float image at a world-space direction.
static glm::vec3 SampleEquirect(const float* pixels, uint32 w, uint32 h, glm::vec3 dir) {
    constexpr float PI = 3.14159265358979323846f;
    float phi   = std::atan2(dir.z, dir.x);                             // [-pi, pi]
    float theta = std::acos(glm::clamp(dir.y, -1.0f, 1.0f));           // [0, pi]
    float u     = phi / (2.0f * PI) + 0.5f;                            // [0, 1]
    float v     = theta / PI;                                           // [0, 1]

    float px = u * static_cast<float>(w - 1);
    float py = v * static_cast<float>(h - 1);
    int x0 = static_cast<int>(px);
    int y0 = static_cast<int>(py);
    int x1 = (x0 + 1) % static_cast<int>(w);   // horizontal wrap
    int y1 = std::min(y0 + 1, static_cast<int>(h) - 1);
    float fx = px - static_cast<float>(x0);
    float fy = py - static_cast<float>(y0);

    auto get = [&](int x, int y) -> glm::vec3 {
        size_t idx = static_cast<size_t>(y * static_cast<int>(w) + x) * 4;
        return glm::vec3(pixels[idx], pixels[idx + 1], pixels[idx + 2]);
    };
    return glm::mix(glm::mix(get(x0, y0), get(x1, y0), fx),
                    glm::mix(get(x0, y1), get(x1, y1), fx), fy);
}

// Map cubemap face + pixel UV → world-space direction (OpenGL / DDS convention: +X,-X,+Y,-Y,+Z,-Z).
static glm::vec3 CubemapFaceDir(int face, float u, float v) {
    float s = 2.0f * u - 1.0f;
    float t = 2.0f * v - 1.0f;
    switch (face) {
        case 0: return glm::normalize(glm::vec3( 1.0f, -t,   -s  ));  // +X
        case 1: return glm::normalize(glm::vec3(-1.0f, -t,    s  ));  // -X
        case 2: return glm::normalize(glm::vec3( s,     1.0f,  t ));  // +Y
        case 3: return glm::normalize(glm::vec3( s,    -1.0f, -t ));  // -Y
        case 4: return glm::normalize(glm::vec3( s,    -t,    1.0f)); // +Z
        default:return glm::normalize(glm::vec3(-s,    -t,   -1.0f)); // -Z
    }
}

// Direction (Z up) -> UV in PBRT v4's equal-area octahedral layout
static glm::vec2 EqualAreaSphereToSquare(const glm::vec3& d) {
    const float x = std::abs(d.x), y = std::abs(d.y), z = std::abs(d.z);
    const float r = std::sqrt(std::max(0.0f, 1.0f - z));
    const float larger = std::max(x, y), smaller = std::min(x, y);

    float phi = larger == 0.0f ? 0.0f : std::atan(smaller / larger) * 2.0f / 3.14159265358979f;
    if (x < y) phi = 1.0f - phi;

    float v = phi * r;
    float u = r - v;
    if (d.z < 0.0f) {  // The lower hemisphere fills the corners
        std::swap(u, v);
        u = 1.0f - u;
        v = 1.0f - v;
    }
    return glm::vec2(std::copysign(u, d.x), std::copysign(v, d.y)) * 0.5f + 0.5f;
}

static glm::vec3 SampleOctahedral(const HDRImageData& image, const glm::vec3& dir) {
    const glm::vec2 uv = EqualAreaSphereToSquare(dir);
    const glm::vec2 size(image.width, image.height);
    const glm::vec2 p = glm::clamp(uv * size - 0.5f, glm::vec2(0.0f), size - 1.0f);
    const uint32 x0 = static_cast<uint32>(p.x), y0 = static_cast<uint32>(p.y);
    const uint32 x1 = std::min(x0 + 1, image.width - 1), y1 = std::min(y0 + 1, image.height - 1);
    const glm::vec2 f = p - glm::vec2(x0, y0);

    auto get = [&](uint32 x, uint32 y) {
        const float* t = image.pixels + (static_cast<size_t>(y) * image.width + x) * image.channels;
        return glm::vec3(t[0], t[1], t[2]);
    };
    return glm::mix(glm::mix(get(x0, y0), get(x1, y0), f.x),
                    glm::mix(get(x0, y1), get(x1, y1), f.x), f.y);
}

} // namespace

glm::vec3 SampleEnvironment(const HDRImageData& image, const glm::mat3& worldToLight, const glm::vec3& dir) {
    if (image.width == image.height) {
        return SampleOctahedral(image, glm::normalize(worldToLight * dir));
    }
    return SampleEquirect(image.pixels, image.width, image.height, dir);
}

namespace {

static void BuildTangentFrame(const glm::vec3& normal, glm::vec3& tangent, glm::vec3& bitangent) {
    const glm::vec3 up = std::abs(normal.y) < 0.999f ? glm::vec3(0.0f, 1.0f, 0.0f)
                                                     : glm::vec3(1.0f, 0.0f, 0.0f);
    tangent   = glm::normalize(glm::cross(up, normal));
    bitangent = glm::cross(normal, tangent);
}

// Point i of N on a Fibonacci spiral: x in (0, 1) and an angle
static glm::vec2 FibonacciSample(int i, int count) {
    constexpr float GOLDEN_RATIO = 1.61803398874989485f;
    return glm::vec2((static_cast<float>(i) + 0.5f) / static_cast<float>(count),
                     2.0f * 3.14159265358979f * std::fmod(static_cast<float>(i) / GOLDEN_RATIO, 1.0f));
}

// Direction i of N, cosine-weighted around the normal
static glm::vec3 CosineSample(int i, int count, const glm::vec3& normal,
                              const glm::vec3& tangent, const glm::vec3& bitangent) {
    const glm::vec2 xi = FibonacciSample(i, count);
    const float cosTheta = std::sqrt(1.0f - xi.x), sinTheta = std::sqrt(xi.x);
    return sinTheta * std::cos(xi.y) * tangent + sinTheta * std::sin(xi.y) * bitangent + cosTheta * normal;
}

// The environment as a light source. Sky images are often black below the horizon, which
// would leave surfaces facing down unlit, so the ground reflects part of the sky's light.
class LightingEnvironment {
public:
    LightingEnvironment(const HDRImageData& image, const glm::mat3& worldToLight)
        : m_Image(image), m_WorldToLight(worldToLight) {
        constexpr float GROUND_ALBEDO = 0.3f;
        constexpr int SAMPLES = 1024;
        const glm::vec3 up(0.0f, 1.0f, 0.0f);
        glm::vec3 tangent, bitangent, sum(0.0f);
        BuildTangentFrame(up, tangent, bitangent);
        for (int i = 0; i < SAMPLES; ++i) {
            sum += SampleEnvironment(image, worldToLight, CosineSample(i, SAMPLES, up, tangent, bitangent));
        }
        m_GroundRadiance = GROUND_ALBEDO * sum / static_cast<float>(SAMPLES);
    }

    glm::vec3 Sample(const glm::vec3& dir) const {
        const glm::vec3 color = SampleEnvironment(m_Image, m_WorldToLight, dir);
        return dir.y < 0.0f ? glm::max(color, m_GroundRadiance) : color;
    }

private:
    const HDRImageData& m_Image;
    glm::mat3 m_WorldToLight;
    glm::vec3 m_GroundRadiance;
};

// Fills an RGBA16F cubemap by calling evaluate(direction, mip) for every texel
template <typename Evaluate>
static Ref<rhi::Texture> BuildCubemap(rhi::GraphicsDevice* device, uint32 faceSize, uint32 mipLevels,
                                      const char* debugName, Evaluate&& evaluate) {
    constexpr float MAX_HALF = 65504.0f;
    std::vector<uint16_t> data;
    for (uint32 mip = 0; mip < mipLevels; ++mip) {
        const uint32 size = std::max(1u, faceSize >> mip);
        for (int face = 0; face < 6; ++face) {
            for (uint32 y = 0; y < size; ++y) {
                for (uint32 x = 0; x < size; ++x) {
                    const glm::vec3 dir = CubemapFaceDir(face,
                        (static_cast<float>(x) + 0.5f) / static_cast<float>(size),
                        (static_cast<float>(y) + 0.5f) / static_cast<float>(size));
                    const glm::vec3 color = glm::clamp(evaluate(dir, mip), 0.0f, MAX_HALF);
                    data.push_back(FloatToHalf(color.r));
                    data.push_back(FloatToHalf(color.g));
                    data.push_back(FloatToHalf(color.b));
                    data.push_back(FloatToHalf(1.0f));
                }
            }
        }
    }

    rhi::TextureDesc desc;
    desc.type        = rhi::TextureType::TextureCube;
    desc.width       = faceSize;
    desc.height      = faceSize;
    desc.mipLevels   = mipLevels;
    desc.arrayLayers = 6;
    desc.format      = rhi::Format::R16G16B16A16_SFLOAT;
    desc.usage       = rhi::TextureUsage::Sampled;
    desc.debugName   = debugName;

    auto texture = device->CreateTexture(desc);
    if (texture) {
        texture->UploadData(data.data(), data.size() * sizeof(uint16_t));
    }
    return texture;
}

static bool IsValidEnvironment(const HDRImageData& image) {
    if (image.pixels && image.width > 0 && image.height > 0 && image.channels == 4) return true;
    METAGFX_ERROR << "Invalid environment image";
    return false;
}

} // anonymous namespace

Ref<rhi::Texture> CreateEnvironmentCubemap(rhi::GraphicsDevice* device, const HDRImageData& image,
                                           const glm::mat3& worldToLight, uint32 faceSize) {
    if (!IsValidEnvironment(image)) return nullptr;
    return BuildCubemap(device, faceSize, 1, "EnvironmentCubemap",
        [&](const glm::vec3& dir, uint32) { return SampleEnvironment(image, worldToLight, dir); });
}

Ref<rhi::Texture> ComputeIrradianceCubemap(rhi::GraphicsDevice* device, const HDRImageData& image,
                                           const glm::mat3& worldToLight, uint32 faceSize) {
    if (!IsValidEnvironment(image)) return nullptr;
    constexpr int SAMPLES = 128;
    const LightingEnvironment environment(image, worldToLight);

    return BuildCubemap(device, faceSize, 1, "IrradianceCubemap",
        [&](const glm::vec3& normal, uint32) {
            glm::vec3 tangent, bitangent;
            BuildTangentFrame(normal, tangent, bitangent);

            glm::vec3 sum(0.0f);
            for (int i = 0; i < SAMPLES; ++i) {
                sum += environment.Sample(CosineSample(i, SAMPLES, normal, tangent, bitangent));
            }
            return sum * (3.14159265358979f / static_cast<float>(SAMPLES));
        });
}

Ref<rhi::Texture> ComputePrefilteredCubemap(rhi::GraphicsDevice* device, const HDRImageData& image,
                                            const glm::mat3& worldToLight, uint32 faceSize) {
    if (!IsValidEnvironment(image)) return nullptr;
    constexpr int SAMPLES = 128;
    constexpr uint32 MIP_LEVELS = 6;
    const LightingEnvironment environment(image, worldToLight);

    return BuildCubemap(device, faceSize, MIP_LEVELS, "PrefilteredCubemap",
        [&](const glm::vec3& normal, uint32 mip) {
            if (mip == 0) return environment.Sample(normal);

            const float roughness = static_cast<float>(mip) / static_cast<float>(MIP_LEVELS - 1);
            const float a2 = roughness * roughness * roughness * roughness;
            glm::vec3 tangent, bitangent;
            BuildTangentFrame(normal, tangent, bitangent);

            // Split-sum approximation: view direction = normal
            glm::vec3 sum(0.0f);
            float totalWeight = 0.0f;
            for (int i = 0; i < SAMPLES; ++i) {
                const glm::vec2 xi = FibonacciSample(i, SAMPLES);
                const float cosTheta = std::sqrt((1.0f - xi.x) / (1.0f + (a2 - 1.0f) * xi.x));
                const float sinTheta = std::sqrt(std::max(0.0f, 1.0f - cosTheta * cosTheta));
                const glm::vec3 halfway = sinTheta * std::cos(xi.y) * tangent +
                                          sinTheta * std::sin(xi.y) * bitangent + cosTheta * normal;
                const glm::vec3 light = 2.0f * cosTheta * halfway - normal;
                const float weight = glm::dot(normal, light);
                if (weight > 0.0f) {
                    sum += environment.Sample(light) * weight;
                    totalWeight += weight;
                }
            }
            return sum / std::max(totalWeight, 1e-4f);
        });
}

glm::vec3 AverageEnvironmentColor(const HDRImageData& image) {
    const size_t texelCount = static_cast<size_t>(image.width) * image.height;
    if (!image.pixels || texelCount == 0 || image.channels < 3) {
        return glm::vec3(0.0f);
    }

    auto texel = [&](size_t i) {
        const float* p = image.pixels + i * image.channels;
        return glm::max(glm::vec3(p[0], p[1], p[2]), glm::vec3(0.0f));
    };
    auto brightness = [](const glm::vec3& c) { return glm::max(c.r, glm::max(c.g, c.b)); };

    std::vector<float> values(texelCount);
    for (size_t i = 0; i < texelCount; ++i) values[i] = brightness(texel(i));
    auto middle = values.begin() + static_cast<std::ptrdiff_t>(texelCount / 2);
    std::nth_element(values.begin(), middle, values.end());
    const float cap = glm::max(20.0f * *middle, 1.0f);

    const bool equalArea = image.width == image.height;
    glm::dvec3 sum(0.0);
    double totalWeight = 0.0;
    for (uint32 y = 0; y < image.height; ++y) {
        // Equirectangular rows cover less of the sphere toward the poles
        const double weight = equalArea
            ? 1.0 : std::sin(3.14159265358979 * (y + 0.5) / image.height);
        for (uint32 x = 0; x < image.width; ++x) {
            glm::vec3 color = texel(static_cast<size_t>(y) * image.width + x);
            const float b = brightness(color);
            if (b > cap) color *= cap / b;  // Keeps the hue
            sum += glm::dvec3(color) * weight;
            totalWeight += weight;
        }
    }
    return glm::vec3(sum / totalWeight);
}

} // namespace utils
} // namespace metagfx
