#pragma once

#include <CoreWebGpu/WebGpuObjects.h>
#include <cstdint>

namespace BECore {

    /**
     * The page's canvas as what a frame is presented into: a surface in the browser's format, written through an sRGB view, and the pass
     * that draws the back buffer into it. The browser shows the canvas when the frame's callback returns; there is no present call.
     */
    class WebGpuCanvas {
    public:
        /// Takes the canvas of @p selector. From here on the canvas gives no other kind of context, WebGL included; false when it has one
        /// already
        [[nodiscard]] bool Create(WGPUInstance instance, WGPUDevice device, const char* selector, uint32_t width, uint32_t height);
        /// The canvas in @p width x @p height pixels
        void Configure(uint32_t width, uint32_t height);
        /// What the next Present() draws: a view of an sRGB texture of the canvas's size
        void SetSource(WGPUTextureView source);
        /// Records the pass into the canvas's texture of this frame, with @p timestamps of the frame timer (null: none); nothing when the
        /// browser gives no texture
        void Present(WGPUCommandEncoder encoder, const WGPUPassTimestampWrites* timestamps) const;
        void Destroy();

        [[nodiscard]] bool IsCreated() const {
            return static_cast<bool>(_surface);
        }

    private:
        WebGpuSurfacePtr _surface;
        WebGpuRenderPipelinePtr _pipeline;
        WebGpuBindGroupPtr _source;
        WGPUDevice _device = nullptr;
        // The format of the canvas and the sRGB one it is written through
        WGPUTextureFormat _format = WGPUTextureFormat_Undefined;
        WGPUTextureFormat _viewFormat = WGPUTextureFormat_Undefined;
    };

}  // namespace BECore
