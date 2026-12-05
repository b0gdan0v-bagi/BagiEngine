#pragma once

#include <BECore/Math/Vec4.h>
#include <BECore/Renderer/IRenderTarget.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Renderer/ITexture.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/PassKey.h>
#include <CoreSdlGpu/SdlGpuDevice.h>
#include <CoreSdlGpu/SdlGpuDriver.h>
#include <CoreSdlGpu/SdlGpuObjects.h>
#include <CoreSdlGpu/SdlGpuRenderTarget.h>
#include <cstdint>
#include <expected>

struct SDL_GPUCommandBuffer;
struct SDL_GPUDevice;
struct SDL_GPUFence;
struct SDL_GPUTexture;
struct SDL_GPUTransferBuffer;

namespace BECore {

    /// Why a backend did not start. NoDriver (the video system cannot start, or SDL offers no device of the driver asked for) is a fact about the
    /// machine and the only answer a GPU test may skip itself on
    CORE_ENUM(SdlGpuError, uint8_t, NoDriver, Failed)

    /**
     * IRenderer on the SDL3 GPU API, without a window: the back buffer is a texture of its own that RequestCapture() reads back. It is not
     * registered with the factory, and the 2D draws are dropped.
     *
     * A frame is BeginFrame() .. Present(): one command buffer, submitted by Present() with a fence. The passes of GetGpuDevice() are recorded
     * into it. Main thread only.
     */
    class SdlGpuRendererBackend : public IRenderer {
    public:
        static constexpr uint32_t kMaxFramesInFlight = 2;

        SdlGpuRendererBackend() = default;
        ~SdlGpuRendererBackend() override = default;

        /// Logs why and returns false: this backend draws into no window
        bool Initialize(IMainWindow& window) override;
        /// Starts the backend with a back buffer of @p width x @p height pixels on @p driver, and the SDL video system when nothing has. A
        /// failed start leaves nothing behind; after Destroy() the backend can start again.
        [[nodiscard]] std::expected<void, SdlGpuError> InitializeOffscreen(uint32_t width, uint32_t height, SdlGpuDriver driver);
        /// Releases every SDL object the backend made. A frame still open is dropped
        void Destroy() override;
        void WaitIdle() override;

        void BeginFrame(const Color& clearColor) override;
        void EndFrame() override;
        /// The colour the next SetRenderTarget() clears its target with, then opaque black again. It never fills the back buffer
        void Clear(const Color& color) override;
        /// Submits the frame; with a capture pending it waits for the GPU and calls back
        void Present() override;
        void RequestCapture(CaptureCallback callback) override;

        void DrawFilledRect(float x, float y, float w, float h, const Color& color) override;
        using IRenderer::DrawTexture;
        void DrawTexture(ITexture& texture, const Rect* srcRect, float dstX, float dstY, float dstW, float dstH, const Color& tint) override;
        void DrawGeometry(ITexture* texture, Span<const GeometryVertex> vertices, Span<const int> indices, float translateX, float translateY) override;

        using IRenderer::CreateTexture;
        /// A texture for IGpuDevice::SetTexture(); one still held at Destroy() loses its SDL texture and is drawn by nothing
        [[nodiscard]] IntrusivePtr<ITexture> CreateTexture(const uint8_t* rgba, uint32_t width, uint32_t height, TextureMips mips) override;
        /// A target for passes; one still held at Destroy() loses its SDL texture and is drawn into by nothing
        [[nodiscard]] IntrusivePtr<IRenderTarget> CreateRenderTarget(uint32_t width, uint32_t height) override;
        /// Binds @p target in an open frame, cleared. Dropped (logged): inside a pass of the device, and a target that is not of this backend
        void SetRenderTarget(IRenderTarget* target) override;
        void UnsetRenderTarget() override;

        /// Made on the first call after a start, null before one and after Destroy()
        [[nodiscard]] IGpuDevice* GetGpuDevice() override;
        [[nodiscard]] String GetNoGpuDeviceReason() const override;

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

        /// The command buffer of the open frame, null between frames
        [[nodiscard]] SDL_GPUCommandBuffer* GetFrameCommands(PassKey<SdlGpuDevice>) const {
            return _commands;
        }
        /// The colour attachment of a pass of @p desc, or why it has none
        [[nodiscard]] std::expected<SdlGpuColorTarget, StringView> FindGpuColorTarget(PassKey<SdlGpuDevice>, const PassDesc& desc) const;
        /// A pass has written the colour of @p renderTarget, null for the back buffer
        void MarkColorWritten(PassKey<SdlGpuDevice>, SdlGpuRenderTarget* renderTarget) {
            if (renderTarget) {
                renderTarget->MarkWritten();
            } else {
                _backBufferWritten = true;
            }
        }
        void CountGpuDraw(PassKey<SdlGpuDevice>, const ITexture* texture, uint64_t triangles) {
            CountDraw(texture, triangles);
        }

    private:
        // Takes a reference on the SDL video system, starting it when nothing has
        bool StartVideo();
        bool CreateBackBuffer(uint32_t width, uint32_t height);
        // Blocks until the GPU is done with the last submit of the frame slot
        void WaitForSlot(uint32_t slot);
        // Fills @p texture with @p linearColor in a pass of its own
        [[nodiscard]] bool ClearColorTexture(SDL_GPUTexture* texture, const Vec4& linearColor);
        // Records the copy of the back buffer into _readback, after its last pass
        bool RecordCapture();
        // The picture the submit behind @p fence copied
        [[nodiscard]] CaptureResult ReadCapture(SDL_GPUFence* fence);
        void AnswerCapture(CaptureResult result);
        void DropDraw2D();

        SDL_GPUDevice* _device = nullptr;
        SDL_GPUTexture* _backBuffer = nullptr;
        SDL_GPUTransferBuffer* _readback = nullptr;
        // The command buffer of the open frame, null between frames
        SDL_GPUCommandBuffer* _commands = nullptr;
        // What the textures and the resources of the device own on _device
        SdlGpuObjects _objects;
        // Null until GetGpuDevice() is asked after a start
        IntrusivePtr<SdlGpuDevice> _gpuDevice;
        bool _gpuDeviceFailed = false;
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
        // Bound by SetRenderTarget(), null for the back buffer
        IntrusivePtr<SdlGpuRenderTarget> _boundTarget;
        // The colour of a Clear() that no SetRenderTarget() has taken yet, linear
        Optional<Vec4> _targetClearColor;
        bool _loggedBoundAtPresent = false;
        bool _holdsVideo = false;
        bool _logged2dDraw = false;
        // The capture request not yet served
        CaptureCallback _captureCallback;
    };

}  // namespace BECore
