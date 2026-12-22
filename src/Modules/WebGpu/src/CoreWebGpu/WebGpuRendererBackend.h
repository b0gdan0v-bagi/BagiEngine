#pragma once

#include <BECore/Math/Vec4.h>
#include <BECore/Renderer/IRenderTarget.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Renderer/ITexture.h>
#include <BECore/Types/Types.h>
#include <CoreWebGpu/WebGpuCanvas.h>
#include <CoreWebGpu/WebGpuObjects.h>
#include <CoreWebGpu/WebGpuReadback.h>
#include <cstdint>

struct SDL_Window;

namespace BECore {

    /**
     * IRenderer on WebGPU in the browser, over the device the page asked for before main() (web/webgpu_device.js). In a window or without
     * one it draws into a back buffer of its own, which RequestCapture() reads back; with a window Present() also draws it into the page's
     * canvas. A frame is BeginFrame() .. Present(). Main thread only.
     *
     * A page without a device fails the start before the canvas is touched, so that a fallback renderer can still take it.
     *
     * It clears and presents: it makes no texture and no render target, and every draw is dropped uncounted.
     */
    class WebGpuRendererBackend : public IRenderer {
        BE_CLASS(WebGpuRendererBackend)

    public:
        WebGpuRendererBackend() = default;
        ~WebGpuRendererBackend() override = default;

        /// Starts in @p window, an SDLMainWindow that is not headless; the back buffer follows the window's size in pixels. The frames are
        /// presented and the backend is destroyed by the application's events
        bool Initialize(IMainWindow& window) override;
        /// Starts the backend with a back buffer of @p width x @p height pixels that nothing shows: no window and no canvas
        [[nodiscard]] bool InitializeOffscreen(uint32_t width, uint32_t height);
        /// Releases every object the backend made. A frame still open is dropped, and a capture not yet answered gets an error
        void Destroy() override;

        void BeginFrame(const Color& clearColor) override;
        void EndFrame() override;
        /// The colour of the next SetRenderTarget(); with no render target there is nothing it applies to
        void Clear(const Color& color) override;
        void Present() override;
        /// The answer comes frames after the Present() that takes the image: the browser maps the copy from its own loop
        void RequestCapture(CaptureCallback callback) override;
        [[nodiscard]] uint32_t GetMaxCaptureDelayFrames() const override;
        /// Returns once the GPU has done what was submitted and every capture is answered, in a page linked with Asyncify (the test page).
        /// Any other page cannot block its thread and returns at once
        void WaitIdle() override;

        [[nodiscard]] std::expected<PixelBuffer, String> DecodeImage(Span<const uint8_t> encoded, uint32_t maxSide) override;
        using IRenderer::CreateTexture;
        [[nodiscard]] IntrusivePtr<ITexture> CreateTexture(const uint8_t* rgba, uint32_t width, uint32_t height, TextureMips mips) override;
        [[nodiscard]] IntrusivePtr<IRenderTarget> CreateRenderTarget(uint32_t width, uint32_t height) override;
        void SetRenderTarget(IRenderTarget* target) override;
        void UnsetRenderTarget() override;
        [[nodiscard]] Color GetOutputClearColor() const override {
            return _frameClear;
        }
        float GetOutputWidth() const override {
            return static_cast<float>(_width);
        }
        float GetOutputHeight() const override {
            return static_cast<float>(_height);
        }

    protected:
        [[nodiscard]] bool PrepareDraw() override {
            return false;
        }
        void SubmitBatch(const RenderBatch& batch) override;

    private:
        // The instance, the page's device and what every start makes of them
        bool CreateDevice();
        // Replaces the back buffer; false for a size the device cannot make
        bool CreateBackBuffer(uint32_t width, uint32_t height);
        // Gives the back buffer and the canvas the window's size. False for a frame that records nothing
        [[nodiscard]] bool FollowWindow();
        // Clears the back buffer with the colour of the frame
        void ClearBackBuffer(WGPUCommandEncoder encoder) const;

        WebGpuInstancePtr _instance;
        WebGpuDevicePtr _device;
        WebGpuQueuePtr _queue;
        // The back buffer: an sRGB texture, so blending is linear as on the other GPU backends, with row 0 on top
        WebGpuTexturePtr _backBuffer;
        WebGpuTextureViewPtr _backBufferView;
        WebGpuCanvas _canvas;
        // The window of Initialize(), null for an offscreen start
        SDL_Window* _window = nullptr;
        uint32_t _width = 0;
        uint32_t _height = 0;
        // The longest side of a texture the device takes
        uint32_t _maxTextureSide = 0;
        // The colour of BeginFrame(), linear: the back buffer encodes on write
        Vec4 _frameClearColor;
        Color _frameClear{0, 0, 0, 255};
        // Between BeginFrame() and Present()
        bool _inFrame = false;
        // The capture request not yet served by a frame
        PendingCapture _capture;
        // The captures a frame took and the browser has not answered
        Vector<IntrusivePtr<WebGpuReadback>> _readbacks;
    };

}  // namespace BECore
