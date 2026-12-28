#pragma once

#include <BECore/GameManager/CoreManager.h>
#include <BECore/RefCounted/New.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Utils/FunctionRef.h>
#include <Common/EngineEnvironment.h>
#include <Common/FrameCapture.h>
#include <CoreWebGpu/WebGpuPageDevice.h>
#include <CoreWebGpu/WebGpuRendererBackend.h>
#include <algorithm>
#include <cstdint>
#include <emscripten/emscripten.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    /// What the shared cases take for the frames a GPU may still be drawing: the browser says nothing of how many it has queued
    inline constexpr uint32_t kWebGpuFramesInFlight = 2;

    /// The backend as the active renderer, which is what picks its loader
    class ActiveWebGpuRenderer {
    public:
        explicit ActiveWebGpuRenderer(WebGpuRendererBackend& backend) {
            CoreManager::GetRendererManager().SetRenderer(IntrusivePtr<IRenderer>(&backend));
        }
        ~ActiveWebGpuRenderer() {
            CoreManager::GetRendererManager().SetRenderer({});
        }
        ActiveWebGpuRenderer(const ActiveWebGpuRenderer&) = delete;
        ActiveWebGpuRenderer& operator=(const ActiveWebGpuRenderer&) = delete;
    };

    /// What level @p level of @p texture holds: @p rows rows of @p rowBytes bytes, of texels or of blocks, without the padding of a copy.
    /// @p size is what they cover, in texels
    inline Vector<uint8_t> ReadWebGpuLevel(WebGpuRendererBackend& backend, WGPUTexture texture, uint32_t level, uint32_t rowBytes, uint32_t rows, const WGPUExtent3D& size) {
        constexpr uint32_t kRowAlignment = 256;
        const uint32_t paddedRow = (rowBytes + kRowAlignment - 1) / kRowAlignment * kRowAlignment;
        const size_t byteSize = static_cast<size_t>(paddedRow) * rows;

        WGPUBufferDescriptor descriptor = WGPU_BUFFER_DESCRIPTOR_INIT;
        descriptor.usage = WGPUBufferUsage_MapRead | WGPUBufferUsage_CopyDst;
        descriptor.size = byteSize;
        const WebGpuOwnBufferPtr buffer(wgpuDeviceCreateBuffer(backend.GetDevice(), &descriptor));

        WGPUTexelCopyTextureInfo source = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
        source.texture = texture;
        source.mipLevel = level;
        WGPUTexelCopyBufferInfo destination = WGPU_TEXEL_COPY_BUFFER_INFO_INIT;
        destination.layout.bytesPerRow = paddedRow;
        destination.layout.rowsPerImage = rows;
        destination.buffer = buffer.get();
        const WebGpuCommandEncoderPtr encoder(wgpuDeviceCreateCommandEncoder(backend.GetDevice(), nullptr));
        wgpuCommandEncoderCopyTextureToBuffer(encoder.get(), &source, &destination, &size);
        const WebGpuCommandBufferPtr commands(wgpuCommandEncoderFinish(encoder.get(), nullptr));
        const WGPUCommandBuffer submitted = commands.get();
        const WebGpuQueuePtr queue(wgpuDeviceGetQueue(backend.GetDevice()));
        wgpuQueueSubmit(queue.get(), 1, &submitted);

        Optional<WGPUMapAsyncStatus> status;
        WGPUBufferMapCallbackInfo callback = WGPU_BUFFER_MAP_CALLBACK_INFO_INIT;
        callback.mode = WGPUCallbackMode_AllowSpontaneous;
        callback.callback = [](WGPUMapAsyncStatus answered, WGPUStringView /*message*/, void* into, void* /*unused*/) { *static_cast<Optional<WGPUMapAsyncStatus>*>(into) = answered; };
        callback.userdata1 = &status;
        wgpuBufferMapAsync(buffer.get(), WGPUMapMode_Read, 0, byteSize, callback);
        while (!status) {
            emscripten_sleep(1);
        }

        Vector<uint8_t> packed;
        const auto* mapped = static_cast<const uint8_t*>(*status == WGPUMapAsyncStatus_Success ? wgpuBufferGetConstMappedRange(buffer.get(), 0, byteSize) : nullptr);
        if (!mapped) {
            ADD_FAILURE() << "level " << level << " could not be read back";
            return packed;
        }
        packed.resize(static_cast<size_t>(rowBytes) * rows);
        for (uint32_t row = 0; row < rows; ++row) {
            std::copy_n(mapped + static_cast<size_t>(row) * paddedRow, rowBytes, packed.data() + static_cast<size_t>(row) * rowBytes);
        }
        return packed;
    }

    /// The stored bytes of a level of an RGBA8 texture of @p width x @p height texels at that level, the top row first
    inline PixelBuffer ReadWebGpuPixels(WebGpuRendererBackend& backend, WGPUTexture texture, uint32_t level, uint32_t width, uint32_t height) {
        return {width, height, ReadWebGpuLevel(backend, texture, level, width * static_cast<uint32_t>(kPixelChannels), height, {width, height, 1})};
    }

    /// The pixels of a render target of @p backend as the frames submitted so far left it
    inline PixelBuffer ReadWebGpuTarget(WebGpuRendererBackend& backend, const IRenderTarget& target) {
        return ReadWebGpuPixels(backend, static_cast<const WebGpuRenderTarget&>(target).GetTexture(), 0, target.GetWidth(), target.GetHeight());
    }

    /// The device reports an error some time after the call that made it, so @p backend waits for its queue first. The count runs over the
    /// whole page: a case compares with the one it took at its start
    inline void ExpectNoWebGpuErrorSince(WebGpuRendererBackend& backend, int errorsBefore) {
        backend.WaitIdle();
        EXPECT_EQ(GetWebGpuPageErrorCount(), errorsBefore) << "the device reported errors: the console has them";
    }

    /// Runs @p body with a backend started off screen with a back buffer of @p width x @p height, expects no device error of it and destroys it
    inline void WithWebGpuBackend(uint32_t width, uint32_t height, FunctionRef<void(WebGpuRendererBackend& backend)> body) {
        EngineEnvironment::EnsureCoreServices();
        const int errorsBefore = GetWebGpuPageErrorCount();
        const IntrusivePtr<WebGpuRendererBackend> backend = New<WebGpuRendererBackend>();
        ASSERT_TRUE(backend->InitializeOffscreen(width, height)) << GetWebGpuPageDeviceReason().c_str();
        body(*backend);
        ExpectNoWebGpuErrorSince(*backend, errorsBefore);
        backend->Destroy();
    }

}  // namespace BECore::Tests
