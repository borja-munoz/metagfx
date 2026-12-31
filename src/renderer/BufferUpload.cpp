// ============================================================================
// src/renderer/BufferUpload.cpp
// ============================================================================
#include "BufferUpload.h"

#include "metagfx/core/Logger.h"
#include "metagfx/rhi/Buffer.h"
#include "metagfx/rhi/CommandBuffer.h"
#include "metagfx/rhi/GraphicsDevice.h"

namespace metagfx {

using namespace rhi;

bool UploadStorageBuffers(GraphicsDevice& device, const std::vector<BufferUpload>& uploads) {
    const uint64 maxSize = device.GetDeviceInfo().maxStorageBufferSize;
    for (const BufferUpload& upload : uploads) {
        if (upload.size > maxSize) {
            METAGFX_ERROR << "Ray tracing: " << upload.name << " need " << upload.size / 1000000
                          << " MB, but the device allows " << maxSize / 1000000 << " MB per buffer";
            return false;
        }
    }

    std::vector<Ref<Buffer>> staging, buffers;
    auto cmd = device.CreateCommandBuffer();
    cmd->Begin();
    for (const BufferUpload& upload : uploads) {
        BufferDesc desc{};
        desc.size = upload.size;
        desc.debugName = upload.name;
        desc.usage = BufferUsage::TransferSrc;
        desc.memoryUsage = MemoryUsage::CPUToGPU;
        staging.push_back(device.CreateBuffer(desc));
        staging.back()->CopyData(upload.data, upload.size);

        desc.usage = BufferUsage::Storage | BufferUsage::TransferDst;
        desc.memoryUsage = MemoryUsage::GPUOnly;
        buffers.push_back(device.CreateBuffer(desc));
        cmd->CopyBuffer(staging.back(), buffers.back(), upload.size);
        cmd->BufferMemoryBarrier(buffers.back(), BufferAccess::CopyWrite, BufferAccess::ComputeRead);
        cmd->BufferMemoryBarrier(buffers.back(), BufferAccess::CopyWrite, BufferAccess::FragmentRead);
    }
    cmd->End();
    device.SubmitAndWait(cmd);

    for (size_t i = 0; i < uploads.size(); ++i) *uploads[i].buffer = buffers[i];
    return true;
}

} // namespace metagfx
