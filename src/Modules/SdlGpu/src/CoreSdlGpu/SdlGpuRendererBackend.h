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
#include <CoreSdlGpu/SdlGpuDevice.h>
#include <CoreSdlGpu/SdlGpuDriver.h>
#include <CoreSdlGpu/SdlGpuFailureStreak.h>
#include <CoreSdlGpu/SdlGpuObjects.h>
#include <CoreSdlGpu/SdlGpuRenderTarget.h>
#include <cstdint>
#include <expected>

struct ImGuiViewport;
struct SDL_GPUCommandBuffer;
struct SDL_GPUDevice;
struct SDL_GPUFence;
struct SDL_GPUGraphicsPipeline;
struct SDL_GPURenderPass;
struct SDL_GPUTexture;
struct SDL_GPUTransferBuffer;
struct SDL_Window;

namespace BECore {

    /// Why a backend did not start. NoDriver (the video system cannot start, or SDL offers no device of the driver asked for) is the only answer a
    /// GPU test may skip itself on. It is not proof that the machine has no driver: SDL answers the same when the loader or the instance failed
    /// this once
    CORE_ENUM(SdlGpuError, uint8_t, NoDriver, Failed)

    class MipChain;

    /**
     * IRenderer on the SDL3 GPU API. In a window or without one it draws into a back buffer of its own, which RequestCapture() reads back;
     * with a window Present() copies it into the swapchain.
     *
     * A frame is BeginFrame() .. Present(): one command buffer, submitted by Present() with a fence. The passes of GetGpuDevice() and the 2D
     * draws are recorded into it, the latter by GpuPainter2D over that device into a render pass the backend keeps open between batches. In
     * a window it also serves the RenderEvents::ImGui*Event, drawing ImGui into the back buffer. Main thread only.
     */
    class SdlGpuRendererBackend : public IRenderer {
        BE_CLASS(SdlGpuRendererBackend)

    public:
        static constexpr uint32_t kMaxFramesInFlight = 2;

        SdlGpuRendererBackend() = default;
        ~SdlGpuRendererBackend() override = default;

        /// Starts in @p window, an SDLMainWindow that is not headless, on Metal (Apple) or SDL's Vulkan driver; the back buffer follows the
        /// window's size in pixels. The frames are presented and the backend is destroyed by the application's events
        bool Initialize(IMainWindow& window) override;
        void SetUncapped(bool uncapped) override {
            _uncapped = uncapped;
        }
        /// Starts the backend with a back buffer of @p width x @p height pixels on @p driver, and the SDL video system when nothing has. A
        /// failed start leaves nothing behind; after Destroy() the backend can start again. With @p debugMode SDL checks the calls of the
        /// device (and Metal's own layer is on): a broken one stops the process instead of drawing something else. Metal then keeps its layer
        /// for the life of the process
        [[nodiscard]] std::expected<void, SdlGpuError> InitializeOffscreen(uint32_t width, uint32_t height, SdlGpuDriver driver, bool debugMode = true);
        /// Releases every SDL object the backend made. A frame still open is dropped
        void Destroy() override;
        void WaitIdle() override;

        void BeginFrame(const Color& clearColor) override;
        void EndFrame() override;
        /// The colour the next SetRenderTarget() clears its target with, then opaque black again. It never fills the back buffer
        void Clear(const Color& color) override;
        /// Submits the frame, with a window also shown in it; with a capture pending it waits for the GPU and calls back
        void Present() override;
        void RequestCapture(CaptureCallback callback) override;
        void RequestTargetCapture(IntrusivePtr<IRenderTarget> target, CaptureCallback callback) override;

        [[nodiscard]] std::expected<PixelBuffer, String> DecodeImage(Span<const uint8_t> encoded, uint32_t maxSide) override;
        [[nodiscard]] ImageDecodeFunction GetPoolImageDecoder() const override;
        using IRenderer::CreateTexture;
        /// A texture for IGpuDevice::SetTexture(); one still held at Destroy() loses its SDL texture and is drawn by nothing
        [[nodiscard]] IntrusivePtr<ITexture> CreateTexture(const uint8_t* rgba, uint32_t width, uint32_t height, TextureMips mips) override;
        [[nodiscard]] IntrusivePtr<ITexture> CreateDataTexture(const uint8_t* rgba, uint32_t width, uint32_t height) override;
        [[nodiscard]] IntrusivePtr<ITexture> CreateHdrTexture(const HdrImage& image) override;
        /// As CreateTexture(), for the pixels of the file @p path, which the texture reports, with the levels @p chain built from them
        [[nodiscard]] IntrusivePtr<ITexture> CreateFileTexture(PoolString path, const uint8_t* rgba, const MipChain& chain);
        /// The same from the blocks of a cooked file, of a format the device samples
        [[nodiscard]] IntrusivePtr<ITexture> CreateFileTexture(PoolString path, const BlockImage& blocks);

        /// Whether the device samples cooked textures as blocks of @p format
        [[nodiscard]] bool SamplesBlockFormat(TextureBlockFormat format) const;
        /// The block format the file loader asks cooked textures in; none: RGBA8
        [[nodiscard]] Optional<TextureBlockFormat> GetSampledBlockFormat() const;
        /// A target for passes; one still held at Destroy() loses its SDL texture and is drawn into by nothing
        [[nodiscard]] IntrusivePtr<IRenderTarget> CreateRenderTarget(uint32_t width, uint32_t height) override;
        /// A target of @p format for the passes of the device (no SetRenderTarget(), no capture, no ImGui); empty for a format the device does not draw into
        [[nodiscard]] IntrusivePtr<IRenderTarget> CreateColorTarget(uint32_t width, uint32_t height, ColorFormat format) override;
        /// The colour of BeginFrame() for the back buffer; for a target bound by SetRenderTarget() the colour of the Clear() before it
        [[nodiscard]] Color GetOutputClearColor() const override;
        /// Binds @p target in an open frame, cleared. Dropped (logged): inside a pass of the device, and a target that is not of this backend
        void SetRenderTarget(IRenderTarget* target) override;
        void UnsetRenderTarget() override;

        /// Null before a start and after Destroy()
        [[nodiscard]] IGpuDevice* GetGpuDevice() override;
        [[nodiscard]] String GetNoGpuDeviceReason() const override;
        [[nodiscard]] bool CanDrawMaterials() const override {
            return true;
        }

        float GetOutputWidth() const override {
            return static_cast<float>(_boundTarget ? _boundTarget->GetWidth() : _width);
        }
        float GetOutputHeight() const override {
            return static_cast<float>(_boundTarget ? _boundTarget->GetHeight() : _height);
        }

        /// SDL's name of @p driver
        [[nodiscard]] static const char* DriverName(SdlGpuDriver driver);
        /// The name of the driver of the started device, as SDL reports it; empty before a start
        [[nodiscard]] const char* GetDriverName() const;
        /// The device of a started backend, else null. The backend owns it until Destroy()
        [[nodiscard]] SDL_GPUDevice* GetSdlDevice() const {
            return _device;
        }

        /// Ends the render pass of the 2D draws, if one is open: SDL begins no other pass while it is
        void EndDrawPass(PassKey<SdlGpuDevice>) {
            EndDrawPass();
        }
        /// The command buffer of the open frame, null between frames
        [[nodiscard]] SDL_GPUCommandBuffer* GetFrameCommands(PassKey<SdlGpuDevice>) const {
            return _commands;
        }
        /// The colour attachment of a pass of @p desc, or why it has none
        [[nodiscard]] std::expected<SdlGpuColorTarget, StringView> FindGpuColorTarget(PassKey<SdlGpuDevice>, const PassDesc& desc) const {
            return FindColorTarget(desc);
        }
        /// A pass has written the colour of @p renderTarget, null for the back buffer
        void MarkColorWritten(PassKey<SdlGpuDevice>, SdlGpuRenderTarget* renderTarget) {
            MarkWritten(renderTarget);
        }
        void CountGpuDraw(PassKey<SdlGpuDevice>, const ITexture* texture, uint64_t triangles, uint32_t instances) {
            CountInstancedDraw(texture, triangles, instances);
        }
        /// The streak that the device's failures of per-frame calls count into, together with the backend's own
        [[nodiscard]] SdlGpuFailureStreak& GetFrameFailures(PassKey<SdlGpuDevice>) {
            return _frameFailures;
        }
        void CountGpuUpload(PassKey<SdlGpuDevice>, uint64_t bytes) {
            CountGeometryUpload(bytes);
        }

    protected:
        // Opens the 2D pass at a draw; refuses it without one, and under a clip that leaves no pixel of the output
        [[nodiscard]] bool PrepareDraw() override;
        [[nodiscard]] bool CanDrawTexture(const ITexture& texture) const override;
        void SubmitBatch(const RenderBatch& batch) override;

    private:
        // Takes a reference on the SDL video system, starting it when nothing has
        bool StartVideo();
        // NoDriver is not logged: how much of a failure it is depends on who starts
        [[nodiscard]] std::expected<void, SdlGpuError> CreateDevice(SdlGpuDriver driver, bool debugMode);
        // What every start makes after its device
        bool CreateFrameResources(uint32_t width, uint32_t height);
        // Takes the swapchain of @p window and sets its colour space and present mode
        bool ClaimWindow(SDL_Window& window);
        // Replaces the back buffer and its read-back buffer; a failure keeps the old ones
        bool CreateBackBuffer(uint32_t width, uint32_t height);
        void ReleaseBackBuffer();
        // Gives the back buffer the window's size. False, after a sleep so that the loop does not spin, for a frame that records nothing
        [[nodiscard]] bool FollowWindow();
        // Records the copy of the back buffer into the window's swapchain image, if there is one. The frame's command buffer must be
        // submitted afterwards: SDL cancels none that holds a swapchain image
        void BlitToSwapchain();
        bool CreateGpuDevice();
        // Blocks until the GPU is done with the last submit of the frame slot
        void WaitForSlot(uint32_t slot);
        // Null (logged) when SDL begins none. @p linearColor is read by a pass that clears
        [[nodiscard]] SDL_GPURenderPass* BeginColorPass(SDL_GPUTexture* texture, PassLoadOp loadOp, const Vec4& linearColor);
        // Fills @p texture with @p linearColor in a pass of its own
        [[nodiscard]] bool ClearColorTexture(SDL_GPUTexture* texture, const Vec4& linearColor);
        [[nodiscard]] std::expected<SdlGpuColorTarget, StringView> FindColorTarget(const PassDesc& desc) const;
        // True with the 2D pass of the output open: it is opened here, unless the frame has no command buffer or the device records a pass
        [[nodiscard]] bool EnsureDrawPass();
        void EndDrawPass();
        // Submits what the open frame recorded, when it has a pass on a render target, and goes on in a new command buffer. A failure to get
        // one leaves no open frame
        void SubmitOffscreenPart();
        // Null is the back buffer
        void MarkWritten(SdlGpuRenderTarget* renderTarget) {
            if (renderTarget) {
                renderTarget->MarkWritten();
                _recordedTargetPass = true;
            } else {
                _backBufferWritten = true;
            }
        }
        // The copy a Present() records for the pending capture, in a download buffer of its own, so that none is kept while no capture is
        // asked for
        struct CaptureCopy {
            SDL_GPUTransferBuffer* buffer = nullptr;
            uint32_t width = 0;
            uint32_t height = 0;
            bool opaque = false;
        };
        // Records the copy of what the pending request asks for, after the last pass of the frame
        [[nodiscard]] std::expected<CaptureCopy, String> RecordCapture();
        // The picture the submit behind @p fence copied; releases the buffer of @p copy
        [[nodiscard]] CaptureResult ReadCapture(const CaptureCopy& copy, SDL_GPUFence* fence);

        // The handlers of the ImGui events, in SdlGpuRendererBackendImGui.cpp
        void OnImGuiInit();
        void OnImGuiNewFrame();
        // Records ImGui's draw data over what the back buffer has. Dropped while a target is bound or the device records a pass
        void OnImGuiRender();
        // The handler of ImGuiShutdownEvent: fails a pending capture of a target, then ShutdownImGui()
        void OnImGuiShutdown();
        // Does nothing unless OnImGuiInit() started ImGui's renderer
        void ShutdownImGui();
        // ImGuiPlatformIO::Renderer_RenderWindow of a window outside the main one
        static void RenderImGuiViewport(ImGuiViewport* viewport, void* renderArgument);
        void DrawImGuiViewport(ImGuiViewport& viewport);

        SDL_GPUDevice* _device = nullptr;
        // The claimed window, null without one
        SDL_Window* _window = nullptr;
        SDL_GPUTexture* _backBuffer = nullptr;
        // The command buffer of the open frame, null between frames
        SDL_GPUCommandBuffer* _commands = nullptr;
        // What the textures and the resources of the device own on _device
        SdlGpuObjects _objects;
        // Made at the start: the 2D draws go through it
        IntrusivePtr<SdlGpuDevice> _gpuDevice;
        GpuPainter2D _painter;
        // The render pass of the 2D draws, in _commands; null while none is open
        SDL_GPURenderPass* _drawPass = nullptr;
        // No batch has been recorded into _drawPass, so the painter and the device know nothing of it
        bool _painterNeedsNewPass = false;
        SdlGpuDriver _driver = SdlGpuDriver::Metal;
        // The fence of the last submit of each frame slot, null for a slot with nothing to wait for
        Array<SDL_GPUFence*, kMaxFramesInFlight> _fences{};
        uint32_t _currentFrame = 0;
        uint32_t _width = 0;
        uint32_t _height = 0;
        // The colour of BeginFrame(), linear: the back buffer encodes on write
        Vec4 _frameClearColor;
        // Something of the open frame wrote the back buffer
        bool _backBufferWritten = false;
        // The command buffer of the open frame has a pass on a render target
        bool _recordedTargetPass = false;
        // Bound by SetRenderTarget(), null for the back buffer
        IntrusivePtr<SdlGpuRenderTarget> _boundTarget;
        // The colour of a Clear() that no SetRenderTarget() has taken yet, linear
        Optional<Vec4> _targetClearColor;
        // The colours as the engine gave them, for GetOutputClearColor(): of BeginFrame(), of the Clear() the bound target was bound with, and of
        // a Clear() no SetRenderTarget() has taken yet
        Color _frameClear{0, 0, 0, 255};
        Color _boundClear{0, 0, 0, 255};
        Color _pendingClear{0, 0, 0, 255};
        bool _loggedBoundAtPresent = false;
        bool _holdsVideo = false;
        bool _loggedDrawInGpuPass = false;
        bool _loggedSetTargetInGpuPass = false;
        bool _loggedUnsetTargetInGpuPass = false;
        bool _loggedAcquireFailure = false;
        SdlGpuFailureStreak _frameFailures;
        bool _uncapped = false;
        // The capture request not yet served; its target is an SdlGpuRenderTarget of this start
        PendingCapture _capture;
        // The SDL_GPUPresentMode of _window
        uint32_t _presentMode = 0;
        // ImGui's renderer is started in the ImGui context of the application
        bool _imguiStarted = false;
        // What ImGui is drawn with into the back buffer and into the swapchain of a window outside the main one, whose format is
        // _imguiWindowFormat (an SDL_GPUTextureFormat)
        SDL_GPUGraphicsPipeline* _imguiPipeline = nullptr;
        SDL_GPUGraphicsPipeline* _imguiWindowPipeline = nullptr;
        uint32_t _imguiWindowFormat = 0;
        bool _loggedImGuiWindow = false;
    };

}  // namespace BECore
