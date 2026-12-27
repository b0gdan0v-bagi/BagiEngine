#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/RefCounted/RefCounted.h>
#include <BECore/Renderer/IRenderer.h>
#include <CoreWebGpu/WebGpuObjects.h>
#include <cstdint>

namespace BECore {

    /**
     * A copy of an RGBA8 texture on its way to the CPU, and the callback that waits for it. The browser answers from its own loop, frames
     * after the copy was submitted, and may do so after its renderer is gone: the object names no renderer and lives until the answer.
     */
    class WebGpuReadback : public RefCounted {
    public:
        /// Records the copy of @p texture, @p width x @p height, into @p encoder. @p opaque answers with an alpha of 255 everywhere
        [[nodiscard]] static IntrusivePtr<WebGpuReadback> Record(WGPUDevice device, WGPUCommandEncoder encoder, WGPUTexture texture, uint32_t width, uint32_t height, bool opaque,
                                                                 CaptureCallback callback);

        /// Asks for the pixels. Called after the submit that carries the copy
        void Map();

        /// The callback has been called or taken away
        [[nodiscard]] bool IsAnswered() const {
            return !_callback;
        }

        /// The callback, unanswered: the pixels that arrive later are nobody's. Empty when it was answered already
        [[nodiscard]] CaptureCallback TakeCallback() {
            return std::move(_callback);
        }

    private:
        static void OnMapped(WGPUMapAsyncStatus status, WGPUStringView message, void* readback, void* /*unused*/);
        void Finish(WGPUMapAsyncStatus status, WGPUStringView message);
        [[nodiscard]] CaptureResult CopyPixels() const;
        [[nodiscard]] size_t GetByteSize() const {
            return static_cast<size_t>(_rowBytes) * _height;
        }

        // Destroyed, not only released: a release leaves the port's copy of the mapped range in the wasm heap
        WebGpuOwnBufferPtr _buffer;
        CaptureCallback _callback;
        uint32_t _width = 0;
        uint32_t _height = 0;
        // The rows of a copy into a buffer start on the alignment the API asks for
        uint32_t _rowBytes = 0;
        bool _opaque = false;
    };

}  // namespace BECore
