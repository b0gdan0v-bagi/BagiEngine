#pragma once

#include <BECore/Math/Vec4.h>
#include <BECore/Renderer/BlockImage.h>
#include <BECore/Renderer/Gpu/GpuPainter2D.h>
#include <BECore/Renderer/IRenderTarget.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Renderer/ITexture.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/PassKey.h>
#include <CoreWebGpu/WebGpuCanvas.h>
#include <CoreWebGpu/WebGpuDevice.h>
#include <CoreWebGpu/WebGpuFrameTimer.h>
#include <CoreWebGpu/WebGpuImGuiRenderer.h>
#include <CoreWebGpu/WebGpuObjects.h>
#include <CoreWebGpu/WebGpuReadback.h>
#include <CoreWebGpu/WebGpuRenderTarget.h>
#include <CoreWebGpu/WebGpuResources.h>
#include <cstdint>

struct SDL_Window;

namespace BECore {

    class MipChain;
    struct WebGpuTextureContext;

    /**
     * IRenderer on WebGPU in the browser, over the device the page asked for before main() (web/webgpu_device.js). In a window or without
     * one it draws into a back buffer of its own, which RequestCapture() reads back; with a window Present() also draws it into the page's
     * canvas. A frame is BeginFrame() .. Present(): one command encoder, submitted by Present(). The passes of GetGpuDevice() and the 2D
     * draws are recorded into it in the order they are made. Main thread only.
     *
     * In a window it serves RenderEvents::ImGui*Event, with ImGui drawn into the back buffer.
     *
     * A page without a device fails the start before the canvas is touched, so that a fallback renderer can still take it. A device the
     * browser takes later ends the frames until another start: nothing more is recorded, every capture answers an error, and in a window the
     * page tells its user.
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
        /// The colour the next SetRenderTarget() clears its target with. It never fills the back buffer
        void Clear(const Color& color) override;
        void Present() override;
        /// The answer comes frames after the Present() that takes the image: the browser maps the copy from its own loop
        void RequestCapture(CaptureCallback callback) override;
        void RequestTargetCapture(IntrusivePtr<IRenderTarget> target, CaptureCallback callback) override;
        [[nodiscard]] uint32_t GetMaxCaptureDelayFrames() const override;
        /// Returns once the GPU has done what was submitted and every capture is answered, in a page linked with Asyncify (the test page).
        /// Any other page cannot block its thread and returns at once
        void WaitIdle() override;

        [[nodiscard]] std::expected<PixelBuffer, String> DecodeImage(Span<const uint8_t> encoded, uint32_t maxSide) override;
        [[nodiscard]] ImageDecodeFunction GetPoolImageDecoder() const override;
        using IRenderer::CreateTexture;
        [[nodiscard]] IntrusivePtr<ITexture> CreateTexture(const uint8_t* rgba, uint32_t width, uint32_t height, TextureMips mips) override;
        [[nodiscard]] IntrusivePtr<ITexture> CreateDataTexture(const uint8_t* rgba, uint32_t width, uint32_t height) override;
        [[nodiscard]] IntrusivePtr<ITexture> CreateHdrTexture(const HdrImage& image) override;
        /// As CreateTexture(), for the pixels of the file @p path, which the texture reports, with the levels @p chain built from them
        [[nodiscard]] IntrusivePtr<ITexture> CreateFileTexture(PoolString path, const uint8_t* rgba, const MipChain& chain);
        /// The same from the blocks of a cooked file; empty for a format the device does not sample
        [[nodiscard]] IntrusivePtr<ITexture> CreateFileTexture(PoolString path, const BlockImage& blocks);
        /// The device has the feature of @p format, which the page asked it for
        [[nodiscard]] bool SamplesBlockFormat(TextureBlockFormat format) const {
            return _blockFormats[static_cast<size_t>(format)];
        }
        /// The first format the device samples, which the file loader asks cooked textures in
        [[nodiscard]] Optional<TextureBlockFormat> GetSampledBlockFormat() const;
        [[nodiscard]] IntrusivePtr<IRenderTarget> CreateRenderTarget(uint32_t width, uint32_t height) override;
        /// A target of @p format for the passes of a device (no SetRenderTarget(), no ImGui)
        [[nodiscard]] IntrusivePtr<IRenderTarget> CreateColorTarget(uint32_t width, uint32_t height, ColorFormat format) override;
        /// Binds and clears at once. Takes a target of CreateRenderTarget(), and nothing outside a frame
        void SetRenderTarget(IRenderTarget* target) override;
        void UnsetRenderTarget() override;
        /// The colour of BeginFrame() for the back buffer; for a target bound by SetRenderTarget() the colour of the Clear() before it
        [[nodiscard]] Color GetOutputClearColor() const override {
            return _boundTarget ? _boundClear : _frameClear;
        }
        float GetOutputWidth() const override {
            return static_cast<float>(_boundTarget ? _boundTarget->GetWidth() : _width);
        }
        float GetOutputHeight() const override {
            return static_cast<float>(_boundTarget ? _boundTarget->GetHeight() : _height);
        }
        /// Null before a start and after Destroy()
        [[nodiscard]] bool MeasuresGpuTime() const override {
            return _frameTimer.IsAvailable();
        }
        [[nodiscard]] IGpuDevice* GetGpuDevice() override {
            return _gpuDevice.Get();
        }
        [[nodiscard]] String GetNoGpuDeviceReason() const override {
            return String("the WebGPU backend is not started");
        }
        /// The page's device, null before a start and after Destroy()
        [[nodiscard]] WGPUDevice GetDevice() const {
            return _device.get();
        }

        /// Between BeginFrame() and Present(): the only time something is recorded
        [[nodiscard]] bool IsInFrame(PassKey<WebGpuDevice>) const {
            return _inFrame;
        }
        /// What the passes of this frame are recorded into
        [[nodiscard]] WGPUCommandEncoder FrameEncoder(PassKey<WebGpuDevice>) {
            return FrameEncoder();
        }
        /// The timestamps a render pass of this frame takes into its descriptor, for FrameStats::gpuMs
        [[nodiscard]] const WGPUPassTimestampWrites* NextPassTimestamps(PassKey<WebGpuDevice>) {
            return _frameTimer.NextPass();
        }
        /// Ends the pass of the 2D draws, since an encoder records one pass at a time
        void EndDrawPass(PassKey<WebGpuDevice>) {
            EndDrawPass();
        }
        /// The colour attachment of a pass of @p desc, or why it has none
        [[nodiscard]] std::expected<WebGpuColorTarget, StringView> FindGpuColorTarget(PassKey<WebGpuDevice>, const PassDesc& desc) const {
            return FindColorTarget(desc);
        }
        void MarkColorWritten(PassKey<WebGpuDevice>, WebGpuRenderTarget* renderTarget) {
            MarkWritten(renderTarget);
        }
        void CountGpuDraw(PassKey<WebGpuDevice>, const ITexture* texture, uint64_t triangles, uint32_t instances) {
            CountInstancedDraw(texture, triangles, instances);
        }
        void CountGpuUpload(PassKey<WebGpuDevice>, uint64_t bytes) {
            CountGeometryUpload(bytes);
        }

    protected:
        /// Opens the pass of the 2D draws; false without a frame, inside a pass of the device and under a clip that leaves no pixel
        [[nodiscard]] bool PrepareDraw() override;
        [[nodiscard]] bool CanDrawTexture(const ITexture& texture) const override;
        [[nodiscard]] bool CanDrawMaterials() const override {
            return true;
        }
        void SubmitBatch(const RenderBatch& batch) override;

    private:
        // The instance, the page's device and what every start makes of them
        bool CreateDevice();
        // Replaces the back buffer; false for a size the device cannot make
        bool CreateBackBuffer(uint32_t width, uint32_t height);
        // Gives the back buffer and the canvas the window's size. False for a frame that records nothing
        [[nodiscard]] bool FollowWindow();
        // What the commands of this frame are recorded into, made at the first of them
        [[nodiscard]] WGPUCommandEncoder FrameEncoder();
        [[nodiscard]] WebGpuTextureContext TextureContext();
        // The pass of the 2D draws into the current output, opened by the first of them; false when none can be drawn
        [[nodiscard]] bool EnsureDrawPass();
        void EndDrawPass();
        // True once the browser has taken the device; the first call that finds it answers the captures and tells the page
        [[nodiscard]] bool NoteDeviceLoss();
        // Answers @p callback and returns true when the device is lost
        [[nodiscard]] bool RefuseCaptureOfLostDevice(CaptureCallback& callback);
        // The callbacks of the captures a frame took, which the browser now answers into nothing
        [[nodiscard]] Vector<CaptureCallback> TakeReadbackCallbacks();
        // Answers @p taken and the request no frame has served with @p error. A callback may call the renderer, so this comes last
        void AnswerCaptures(Vector<CaptureCallback>& taken, StringView error);
        // The RenderEvents::ImGui*Event (WebGpuRendererBackendImGui.cpp)
        void OnImGuiInit();
        void OnImGuiNewFrame();
        void OnImGuiRender();
        void ShutdownImGui();
        [[nodiscard]] std::expected<WebGpuColorTarget, StringView> FindColorTarget(const PassDesc& desc) const;
        void MarkWritten(WebGpuRenderTarget* renderTarget) {
            if (renderTarget) {
                renderTarget->MarkWritten();
            } else {
                _backBufferWritten = true;
            }
        }

        WebGpuInstancePtr _instance;
        WebGpuDevicePtr _device;
        WebGpuQueuePtr _queue;
        // The back buffer: an sRGB texture, so blending is linear as on the other GPU backends, with row 0 on top
        WebGpuTexturePtr _backBuffer;
        WebGpuTextureViewPtr _backBufferView;
        WebGpuCanvas _canvas;
        WebGpuFrameTimer _frameTimer;
        // Between the first command of a frame and its submit
        WebGpuCommandEncoderPtr _encoder;
        // What the textures and the targets own on the device
        WebGpuResources _resources;
        IntrusivePtr<WebGpuDevice> _gpuDevice;
        GpuPainter2D _painter;
        WebGpuImGuiRenderer _imgui;
        // OnImGuiInit() started the SDL3 platform backend, so ShutdownImGui() ends it
        bool _imguiPlatformStarted = false;
        // The pass of the 2D draws, open until something else records into the frame's encoder
        WebGpuRenderPassPtr _drawPass;
        // No batch has been recorded into _drawPass, so the painter and the device know nothing of it
        bool _painterNeedsNewPass = false;
        // Bound by SetRenderTarget(), null for the back buffer
        IntrusivePtr<WebGpuRenderTarget> _boundTarget;
        // The window of Initialize(), null for an offscreen start
        SDL_Window* _window = nullptr;
        uint32_t _width = 0;
        uint32_t _height = 0;
        // The longest side of a texture the device takes
        uint32_t _maxTextureSide = 0;
        // By TextureBlockFormat: what the device samples
        Array<bool, EnumUtils<TextureBlockFormat>::Count()> _blockFormats{};
        // The colour of BeginFrame(), linear: the back buffer encodes on write
        Vec4 _frameClearColor;
        // The colour of a Clear() that no SetRenderTarget() has taken yet, linear
        Optional<Vec4> _targetClearColor;
        // The colours as the engine gave them, for GetOutputClearColor(): of BeginFrame(), of the Clear() the bound target was bound with, and of
        // a Clear() no SetRenderTarget() has taken yet
        Color _frameClear{0, 0, 0, 255};
        Color _boundClear{0, 0, 0, 255};
        Color _pendingClear{0, 0, 0, 255};
        bool _loggedBoundAtPresent = false;
        bool _loggedDrawInGpuPass = false;
        bool _loggedSetTargetInGpuPass = false;
        bool _loggedUnsetTargetInGpuPass = false;
        // Something of this frame has drawn into the back buffer; Present() clears one that nothing has
        bool _backBufferWritten = false;
        // Between BeginFrame() and Present()
        bool _inFrame = false;
        // NoteDeviceLoss() has found the device gone
        bool _deviceLost = false;
        // The capture request not yet served by a frame; its target is a WebGpuRenderTarget of this start
        PendingCapture _capture;
        // The captures a frame took and the browser has not answered
        Vector<IntrusivePtr<WebGpuReadback>> _readbacks;
    };

}  // namespace BECore
