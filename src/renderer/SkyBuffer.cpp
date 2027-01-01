// ============================================================================
// src/renderer/SkyBuffer.cpp
// ============================================================================
#include "SkyBuffer.h"

#include "BufferUpload.h"
#include "metagfx/core/Logger.h"
#include "metagfx/renderer/SkyLight.h"
#include "metagfx/rhi/Buffer.h"
#include "metagfx/rhi/GraphicsDevice.h"

#include <cmath>
#include <cstring>
#include <optional>
#include <vector>

namespace metagfx {

namespace {

// These match path_scene.glsl
struct Header {
    glm::vec4 skyFromWorld[3];
    glm::vec4 worldFromSky[3];
    uint32 size;
    uint32 padding[3];
};
static_assert(sizeof(Header) == 112);
constexpr size_t TEXEL_SIZE = 24;  // SkyTexel without its padding

} // namespace

Ref<rhi::Buffer> CreateSkyBuffer(rhi::GraphicsDevice& device, const SkyLight* sky) {
    std::optional<SkyLight> smaller;
    const double allowed = static_cast<double>(device.GetDeviceInfo().maxStorageBufferSize - sizeof(Header)) / TEXEL_SIZE;
    if (sky && std::pow(static_cast<double>(sky->GetSize()), 2.0) > allowed) {
        smaller = sky->Resized(static_cast<uint32>(std::sqrt(allowed)));
        METAGFX_WARN << "The sky has " << sky->GetSize() << " pixels per side, but the device only allows " << smaller->GetSize();
        sky = &*smaller;
    }

    Header header{};
    if (sky) {
        for (int i = 0; i < 3; ++i) {
            header.skyFromWorld[i] = glm::vec4(sky->GetWorldToLight()[i], 0.0f);
            header.worldFromSky[i] = glm::vec4(sky->GetLightToWorld()[i], 0.0f);
        }
        header.size = sky->GetSize();
    }
    const size_t count = static_cast<size_t>(header.size) * header.size;
    std::vector<uint8> data(sizeof(header) + TEXEL_SIZE * (count > 0 ? count : 1));  // Shaders need at least one
    std::memcpy(data.data(), &header, sizeof(header));
    for (size_t i = 0; i < count; ++i) {
        std::memcpy(&data[sizeof(header) + TEXEL_SIZE * i], &sky->GetTexels()[i], TEXEL_SIZE);
    }
    Ref<rhi::Buffer> buffer;
    UploadStorageBuffers(device, { { data.data(), data.size(), "Sky", &buffer } });
    return buffer;
}

} // namespace metagfx
