#pragma once

#include <BECore/Math/Vec4.h>
#include <BECore/Renderer/BlockImage.h>
#include <BECore/Renderer/Gpu/GpuPainter2D.h>
#include <BECore/Renderer/IRenderTarget.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Renderer/ITexture.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/PassKey.h>
#include <CoreWebGl/WebGlDevice.h>
#include <CoreWebGl/WebGlFrameTimer.h>
#include <CoreWebGl/WebGlImGuiRenderer.h>
#include <CoreWebGl/WebGlObjects.h>
#include <CoreWebGl/WebGlRenderTarget.h>
#include <Events/SDLEvents.h>
#include <cstdint>

struct SDL_GLContextState;
struct SDL_Window;

namespace BECore {

    class MipChain;

    /**
     * IRenderer on WebGL 2 in the browser and on OpenGL ES 3.0 on Android, the GPU backend of a phone. In a window or without one it draws
     * into a back buffer of its own, which RequestCapture() reads back; with a window Present() also draws it into the window (the canvas
     * of a page). A frame is BeginFrame() .. Present(). One backend at a time: a page has one canvas and so one context. Main thread only.
     *
     * A context SDL had to make again (Android, SDLEvents::RenderDeviceResetEvent) has none of the backend's objects: the backend puts a
     * context of its own in its place and makes them again in two phases, as SDLRendererBackend does (RenderEvents::DeviceResetEvent,
     * DeviceRestoredEvent). The textures of files and the render targets keep their objects; a texture made from pixels is refused from
     * then on. `--webgl-lose-context=N` loses the context after N presented frames, to check it.
     *
     * The passes of GetGpuDevice() and the 2D draws, which GpuPainter2D records through that device, are GL calls made as they come.
     *
     * In a window it serves RenderEvents::ImGui*Event, with ImGui drawn into the back buffer.
     */
    class WebGlRendererBackend : public IRenderer {
        BE_CLASS(WebGlRendererBackend)

    public:
        WebGlRendererBackend() = default;
        ~WebGlRendererBackend() override = default;

        /// Starts in @p window, an SDLMainWindow that is not headless; the back buffer follows the window's size in pixels. The frames are
        /// presented and the backend is destroyed by the application's events
        bool Initialize(IMainWindow& window) override;
        void SetUncapped(bool uncapped) override {
            _uncapped = uncapped;
        }
        /// Starts the backend with a back buffer of @p width x @p height pixels that nothing shows, on a window of its own, and the SDL video
        /// system when nothing has. A failed start leaves nothing behind; after Destroy() the backend can start again.
        [[nodiscard]] bool InitializeOffscreen(uint32_t width, uint32_t height);
        /// Deletes every GL object the backend made and gives the context back. A frame still open is dropped
        void Destroy() override;

        void BeginFrame(const Color& clearColor) override;
        void EndFrame() override;
        /// The colour the next SetRenderTarget() clears its target with. It never fills the back buffer
        void Clear(const Color& color) override;
        void Present() override;
        void RequestCapture(CaptureCallback callback) override;
        void RequestTargetCapture(IntrusivePtr<IRenderTarget> target, CaptureCallback callback) override;

        [[nodiscard]] std::expected<PixelBuffer, String> DecodeImage(Span<const uint8_t> encoded, uint32_t maxSide) override;
        [[nodiscard]] ImageDecodeFunction GetPoolImageDecoder() const override;
        using IRenderer::CreateTexture;
        /// A texture still held at Destroy() loses its GL texture and is drawn by nothing
        [[nodiscard]] IntrusivePtr<ITexture> CreateTexture(const uint8_t* rgba, uint32_t width, uint32_t height, TextureMips mips) override;
        [[nodiscard]] IntrusivePtr<ITexture> CreateDataTexture(const uint8_t* rgba, uint32_t width, uint32_t height) override;
        [[nodiscard]] IntrusivePtr<ITexture> CreateHdrTexture(const HdrImage& image) override;
        /// As CreateTexture(), for the pixels of the file @p path, which the texture reports, with the levels @p chain built from them
        [[nodiscard]] IntrusivePtr<ITexture> CreateFileTexture(PoolString path, const uint8_t* rgba, const MipChain& chain);
        /// The same from the blocks of a cooked file; empty for a format the context does not sample
        [[nodiscard]] IntrusivePtr<ITexture> CreateFileTexture(PoolString path, const BlockImage& blocks);

        /// Whether the context samples cooked textures as blocks of @p format. A context made again is asked again
        [[nodiscard]] bool SamplesBlockFormat(TextureBlockFormat format) const {
            return _context && _blockFormats[static_cast<size_t>(format)];
        }
        /// The block format the file loader asks cooked textures in; none: RGBA8
        [[nodiscard]] Optional<TextureBlockFormat> GetSampledBlockFormat() const;
        /// A target still held at Destroy() loses its GL objects and is drawn into by nothing
        [[nodiscard]] IntrusivePtr<IRenderTarget> CreateRenderTarget(uint32_t width, uint32_t height) override;
        /// A target of @p format for the passes of the device (no SetRenderTarget(), no ImGui); empty for a format the context does not draw into
        [[nodiscard]] IntrusivePtr<IRenderTarget> CreateColorTarget(uint32_t width, uint32_t height, ColorFormat format) override;
        /// The colour of BeginFrame() for the back buffer; for a target bound by SetRenderTarget() the colour of the Clear() before it
        [[nodiscard]] Color GetOutputClearColor() const override;
        /// Binds @p target in an open frame, cleared. Dropped (logged) for a target that is not of this backend and for one that is not of
        /// CreateRenderTarget(): the 2D pipelines have the back buffer's format
        void SetRenderTarget(IRenderTarget* target) override;
        void UnsetRenderTarget() override;

        float GetOutputWidth() const override {
            return static_cast<float>(_boundTarget ? _boundTarget->GetWidth() : _width);
        }
        float GetOutputHeight() const override {
            return static_cast<float>(_boundTarget ? _boundTarget->GetHeight() : _height);
        }

        /// The device of a started backend, else null. It is a WebGlDevice
        [[nodiscard]] bool MeasuresGpuTime() const override {
            return _frameTimer.IsAvailable();
        }
        [[nodiscard]] IGpuDevice* GetGpuDevice() override {
            return _gpuDevice.Get();
        }
        [[nodiscard]] String GetNoGpuDeviceReason() const override;
        [[nodiscard]] bool CanDrawMaterials() const override {
            return true;
        }

        /// The context draws into GL_RGBA16F (EXT_color_buffer_float is on); asked at each context
        [[nodiscard]] bool SupportsFloatTargets(PassKey<WebGlDevice>) const {
            return _context && _floatTargets;
        }
        /// Between BeginFrame() and Present(): the only time something is recorded
        [[nodiscard]] bool IsInFrame(PassKey<WebGlDevice>) const {
            return _inFrame;
        }
        /// Something else is about to draw: the next 2D draw starts its output again
        void EndDrawPass(PassKey<WebGlDevice>) {
            EndDrawPass();
        }
        /// The colour attachment of a pass of @p desc, or why it has none
        [[nodiscard]] std::expected<WebGlColorTarget, StringView> FindGpuColorTarget(PassKey<WebGlDevice>, const PassDesc& desc) const {
            return FindColorTarget(desc);
        }
        /// A pass has written the colour of @p renderTarget, null for the back buffer
        void MarkColorWritten(PassKey<WebGlDevice>, WebGlRenderTarget* renderTarget) {
            MarkWritten(renderTarget);
        }
        void CountGpuDraw(PassKey<WebGlDevice>, const ITexture* texture, uint64_t triangles, uint32_t instances) {
            CountInstancedDraw(texture, triangles, instances);
        }
        void CountGpuUpload(PassKey<WebGlDevice>, uint64_t bytes) {
            CountGeometryUpload(bytes);
        }

    protected:
        // Starts the 2D output at a draw; refuses one without a frame, inside a pass of the device and under a clip that leaves no pixel
        [[nodiscard]] bool PrepareDraw() override;
        [[nodiscard]] bool CanDrawTexture(const ITexture& texture) const override;
        void SubmitBatch(const RenderBatch& batch) override;

    private:
        // Takes a reference on the SDL video system, starting it when nothing has
        bool StartVideo();
        // Makes the context of @p window current and puts into it every state the backend relies on
        bool CreateContext(SDL_Window& window);
        // What every start makes after its context
        bool CreateFrameResources(uint32_t width, uint32_t height);
        // Replaces the back buffer; a failure keeps the old one
        bool CreateBackBuffer(uint32_t width, uint32_t height);
        void ReleaseBackBuffer();
        bool CreatePresentPass();
        void CreateGpuDevice();
        [[nodiscard]] std::expected<WebGlColorTarget, StringView> FindColorTarget(const PassDesc& desc) const;
        // True with _drawTarget set: the output the 2D draws go to, cleared if nothing had written it
        [[nodiscard]] bool EnsureDrawPass();
        void EndDrawPass() {
            _drawTarget.reset();
        }
        // Null is the back buffer
        void MarkWritten(WebGlRenderTarget* renderTarget) {
            if (renderTarget) {
                renderTarget->MarkWritten();
            } else {
                _backBufferWritten = true;
            }
        }
        // Gives the back buffer the window's size. False for a frame that records nothing
        [[nodiscard]] bool FollowWindow();
        // Draws the back buffer into the canvas
        void DrawToCanvas();
        void SetSwapInterval();
        void OnRenderDeviceReset(const SDLEvents::RenderDeviceResetEvent& event);
        struct RemadeCounts {
            size_t textures = 0;
            size_t targets = 0;
            size_t failed = 0;
        };
        // Pixels again for the textures of files the cache holds, storage again for the render targets, in the context of now
        RemadeCounts RemakeResources();
        // Destroys the context and queues SDL's reset, as Android does with a context it did not keep (--webgl-lose-context)
        void LoseContextForCheck();
        // The RenderEvents::ImGui*Event (WebGlRendererBackendImGui.cpp)
        void OnImGuiInit();
        void OnImGuiNewFrame();
        void OnImGuiRender();
        void ShutdownImGui();
        [[nodiscard]] CaptureResult ReadCapture() const;

        SDL_GLContextState* _context = nullptr;
        // The window of Initialize(), null for an offscreen start
        SDL_Window* _window = nullptr;
        // The window an offscreen start made for its context, which this backend owns
        SDL_Window* _offscreenWindow = nullptr;
        // The back buffer: an sRGB texture, so blending is linear as on the other GPU backends, and its framebuffer
        uint32_t _backBufferTexture = 0;
        uint32_t _backBufferFramebuffer = 0;
        uint32_t _presentProgram = 0;
        // Without attributes: the present pass makes its triangle in the vertex shader
        uint32_t _presentVertexArray = 0;
        uint32_t _width = 0;
        uint32_t _height = 0;
        // The longest side of a texture the context takes
        uint32_t _maxTextureSide = 0;
        // By TextureBlockFormat: what the context of now samples
        Array<bool, EnumUtils<TextureBlockFormat>::Count()> _blockFormats{};
        // The context draws into GL_RGBA16F
        bool _floatTargets = false;
        // The highest anisotropy level the context of now samples at
        uint32_t _maxAnisotropy = 1;
        // What the textures and the targets own in the context
        WebGlObjects _objects;
        // Bound by SetRenderTarget(), null for the back buffer
        IntrusivePtr<WebGlRenderTarget> _boundTarget;
        IntrusivePtr<WebGlDevice> _gpuDevice;
        GpuPainter2D _painter;
        WebGlFrameTimer _frameTimer;
        WebGlImGuiRenderer _imgui;
        // OnImGuiInit() started the SDL3 platform backend, so ShutdownImGui() ends it
        bool _imguiPlatformStarted = false;
        // The output the 2D draws are in, until something else draws: GL has no pass object to keep open
        Optional<WebGlColorTarget> _drawTarget;
        // No batch has been recorded into _drawTarget, so the painter and the device know nothing of it
        bool _painterNeedsNewPass = false;
        // Something has written the back buffer in this frame
        bool _backBufferWritten = false;
        bool _loggedDrawInGpuPass = false;
        // The colour of BeginFrame(), linear: the back buffer encodes on write
        Vec4 _frameClearColor;
        // The colour of a Clear() that no SetRenderTarget() has taken yet, linear
        Optional<Vec4> _targetClearColor;
        // The colours as the engine gave them, for GetOutputClearColor(): of BeginFrame(), of the Clear() the bound target was bound with, and of
        // a Clear() no SetRenderTarget() has taken yet
        Color _frameClear{0, 0, 0, 255};
        Color _boundClear{0, 0, 0, 255};
        Color _pendingClear{0, 0, 0, 255};
        // Between BeginFrame() and Present()
        bool _inFrame = false;
        bool _holdsVideo = false;
        bool _uncapped = false;
        bool _loggedBoundAtPresent = false;
        // The context was lost and none could be set up in its place: no frame is recorded
        bool _contextLost = false;
        // Of --webgl-lose-context, 0 for none
        uint64_t _loseContextAtFrame = 0;
        uint64_t _presentedFrames = 0;
        // The capture request not yet served; its target is a WebGlRenderTarget of this start
        PendingCapture _capture;
    };

}  // namespace BECore
