#include "SdlGpuRendererBackend.h"

#include <BECore/Logger/LogEvent.h>
#include <BECore/MainWindow/IMainWindow.h>
#include <BECore/Renderer/Gpu/GpuValidation.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <CoreSdlGpu/SdlGpuFormats.h>
#include <CoreSdlGpu/SdlGpuShaderTable.h>
#include <CoreSdlGpu/SdlGpuTexture.h>
#include <SDL3/SDL_gpu.h>
#include <SDL3/SDL_hints.h>
#include <SDL3/SDL_init.h>
#include <SDL3/SDL_platform_defines.h>

namespace BECore {

    namespace {

        constexpr size_t kBytesPerPixel = 4;
        // SDL checks the calls of the device (and Metal's own layer is on): a broken one stops the process instead of drawing something else
        constexpr bool kDebugMode = true;
        constexpr const char* kHintEnabled = "1";
        // What a target is cleared with when no Clear() named a colour
        const Vec4 kOpaqueBlack{0.0f, 0.0f, 0.0f, 1.0f};
#if !defined(SDL_PLATFORM_APPLE)
        constexpr const char* kOffscreenVideoDriver = "offscreen";
#endif

        /// Sets an SDL hint for the length of a scope and puts the previous value back
        class ScopedHint {
        public:
            ScopedHint(const char* name, const char* value) : _name(name) {
                if (const char* previous = SDL_GetHint(name)) {
                    _previous = String(previous);
                }
                SDL_SetHint(name, value);
            }
            ~ScopedHint() {
                if (_previous) {
                    SDL_SetHint(_name, _previous->c_str());
                } else {
                    SDL_ResetHint(_name);
                }
            }

            ScopedHint(const ScopedHint&) = delete;
            ScopedHint& operator=(const ScopedHint&) = delete;

        private:
            const char* _name;
            Optional<String> _previous;
        };

    }  // namespace

    const char* SdlGpuRendererBackend::DriverName(SdlGpuDriver driver) {
        return driver == SdlGpuDriver::Metal ? "metal" : "vulkan";
    }

    const char* SdlGpuRendererBackend::GetDriverName() const {
        return _device ? SDL_GetGPUDeviceDriver(_device) : "";
    }

    bool SdlGpuRendererBackend::Initialize(IMainWindow& /*window*/) {
        LOG_ERROR("SdlGpuRendererBackend: it draws into no window, only InitializeOffscreen() starts it");
        return false;
    }

    std::expected<void, SdlGpuError> SdlGpuRendererBackend::InitializeOffscreen(uint32_t width, uint32_t height, SdlGpuDriver driver) {
        BE_PROFILE_SCOPE("SdlGpu::InitializeOffscreen");
        if (_device) {
            LOG_ERROR("SdlGpuRendererBackend: already started");
            return std::unexpected(SdlGpuError::Failed);
        }
        if (width == 0 || height == 0) {
            LOG_ERROR("SdlGpuRendererBackend: a back buffer of {} x {} has no pixels", width, height);
            return std::unexpected(SdlGpuError::Failed);
        }
        if (!StartVideo()) {
            return std::unexpected(SdlGpuError::NoDriver);
        }
        const SDL_GPUShaderFormat format = SdlGpuShaderFormatOf(driver);
        if (!SDL_GPUSupportsShaderFormats(format, DriverName(driver))) {
            LOG_INFO("SdlGpuRendererBackend: SDL offers no {} device: {}", DriverName(driver), SDL_GetError());
            Destroy();
            return std::unexpected(SdlGpuError::NoDriver);
        }
        _device = SDL_CreateGPUDevice(format, kDebugMode, DriverName(driver));
        if (!_device) {
            LOG_ERROR("SdlGpuRendererBackend: cannot make a {} device: {}", DriverName(driver), SDL_GetError());
            Destroy();
            return std::unexpected(SdlGpuError::Failed);
        }
        _objects.Initialize(*_device);
        _driver = driver;
        if (!CreateBackBuffer(width, height) || !CreateGpuDevice()) {
            Destroy();
            return std::unexpected(SdlGpuError::Failed);
        }
        SetBatchingEnabled(true);
        LOG_INFO("SdlGpuRendererBackend: Initialized offscreen on {}, {} x {}", GetDriverName(), width, height);
        return {};
    }

    bool SdlGpuRendererBackend::StartVideo() {
        const bool running = (SDL_WasInit(SDL_INIT_VIDEO) & SDL_INIT_VIDEO) != 0;
        // The hints are read while the subsystem starts, so they matter only when nothing has started it
        Optional<ScopedHint> hint;
        if (!running) {
#if defined(SDL_PLATFORM_APPLE)
            // Only Cocoa has Metal. As a background app the process gets no Dock icon and does not take the focus
            hint.emplace(SDL_HINT_MAC_BACKGROUND_APP, kHintEnabled);
#else
            hint.emplace(SDL_HINT_VIDEO_DRIVER, kOffscreenVideoDriver);
#endif
        }
        if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) {
            LOG_INFO("SdlGpuRendererBackend: cannot start the video system: {}", SDL_GetError());
            return false;
        }
        _holdsVideo = true;
        return true;
    }

    bool SdlGpuRendererBackend::CreateBackBuffer(uint32_t width, uint32_t height) {
        SDL_GPUTextureCreateInfo texture{};
        texture.type = SDL_GPU_TEXTURETYPE_2D;
        texture.format = kSdlGpuColorFormat;
        texture.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
        texture.width = width;
        texture.height = height;
        texture.layer_count_or_depth = 1;
        texture.num_levels = 1;
        texture.sample_count = SDL_GPU_SAMPLECOUNT_1;
        _backBuffer = SDL_CreateGPUTexture(_device, &texture);
        if (!_backBuffer) {
            LOG_ERROR("SdlGpuRendererBackend: cannot make the back buffer: {}", SDL_GetError());
            return false;
        }

        SDL_GPUTransferBufferCreateInfo readback{};
        readback.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
        readback.size = static_cast<Uint32>(static_cast<size_t>(width) * height * kBytesPerPixel);
        _readback = SDL_CreateGPUTransferBuffer(_device, &readback);
        if (!_readback) {
            LOG_ERROR("SdlGpuRendererBackend: cannot make the read-back buffer: {}", SDL_GetError());
            return false;
        }
        _width = width;
        _height = height;
        return true;
    }

    bool SdlGpuRendererBackend::CreateGpuDevice() {
        IntrusivePtr<SdlGpuDevice> device = New<SdlGpuDevice>();
        if (!device->Initialize(*this, *_device, _driver, _objects)) {
            return false;
        }
        _gpuDevice = std::move(device);
        return true;
    }

    void SdlGpuRendererBackend::Destroy() {
        // The open batch is not submitted; dropping it releases its texture while the device is there
        DiscardBatch();
        if (_device) {
            _painter.Reset();
            // A command buffer with an open pass can be neither submitted nor cancelled; the device ends its own
            EndDrawPass();
            if (_gpuDevice) {
                _gpuDevice->Destroy();
                _gpuDevice = {};
            }
            if (_commands) {
                SDL_CancelGPUCommandBuffer(_commands);
                _commands = nullptr;
            }
            _boundTarget = {};
            SDL_WaitForGPUIdle(_device);
            for (SDL_GPUFence*& fence : _fences) {
                if (fence) {
                    SDL_ReleaseGPUFence(_device, fence);
                    fence = nullptr;
                }
            }
            if (_readback) {
                SDL_ReleaseGPUTransferBuffer(_device, _readback);
                _readback = nullptr;
            }
            if (_backBuffer) {
                SDL_ReleaseGPUTexture(_device, _backBuffer);
                _backBuffer = nullptr;
            }
            _objects.Destroy();
            SDL_DestroyGPUDevice(_device);
            _device = nullptr;
        }
        // After the device, which needs the video system to the end
        if (_holdsVideo) {
            SDL_QuitSubSystem(SDL_INIT_VIDEO);
            _holdsVideo = false;
        }
        _width = 0;
        _height = 0;
        _currentFrame = 0;
        _backBufferWritten = false;
        _loggedDrawInGpuPass = false;
        _targetClearColor.reset();
        _loggedBoundAtPresent = false;

        // Last: the callback may call the renderer
        AnswerCapture(std::unexpected(String("the renderer was destroyed before the capture was taken")));
    }

    void SdlGpuRendererBackend::WaitIdle() {
        BE_PROFILE_SCOPE("SdlGpu::WaitIdle");
        Flush();
        if (_device) {
            SDL_WaitForGPUIdle(_device);
        }
    }

    void SdlGpuRendererBackend::WaitForSlot(uint32_t slot) {
        SDL_GPUFence*& fence = _fences[slot];
        if (!fence) {
            return;
        }
        BE_PROFILE_SCOPE("SdlGpu::WaitFence");
        if (!SDL_WaitForGPUFences(_device, true, &fence, 1)) {
            LOG_ERROR("SdlGpuRendererBackend: waiting for the GPU failed: {}", SDL_GetError());
        }
        SDL_ReleaseGPUFence(_device, fence);
        fence = nullptr;
    }

    void SdlGpuRendererBackend::BeginFrame(const Color& clearColor) {
        Flush();  // quads of the frame before never land in this one
        if (!_device) {
            return;
        }
        if (!_commands) {
            WaitForSlot(_currentFrame);
            _commands = SDL_AcquireGPUCommandBuffer(_device);
            if (!_commands) {
                LOG_ERROR("SdlGpuRendererBackend: no command buffer for the frame: {}", SDL_GetError());
                return;
            }
            _backBufferWritten = false;
            _gpuDevice->BeginFrame();
        }
        _frameClearColor = ColorToLinear(clearColor);
    }

    void SdlGpuRendererBackend::EndFrame() {
        Flush();
    }

    void SdlGpuRendererBackend::Clear(const Color& color) {
        Flush();
        _targetClearColor = ColorToLinear(color);
    }

    SDL_GPURenderPass* SdlGpuRendererBackend::BeginColorPass(SDL_GPUTexture* texture, PassLoadOp loadOp, const Vec4& linearColor) {
        SDL_GPUColorTargetInfo target{};
        target.texture = texture;
        target.clear_color = SDL_FColor{linearColor.x, linearColor.y, linearColor.z, linearColor.w};
        target.load_op = loadOp == PassLoadOp::Load ? SDL_GPU_LOADOP_LOAD : SDL_GPU_LOADOP_CLEAR;
        target.store_op = SDL_GPU_STOREOP_STORE;
        SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(_commands, &target, 1, nullptr);
        if (!pass) {
            LOG_ERROR("SdlGpuRendererBackend: cannot begin a pass on a colour target: {}", SDL_GetError());
        }
        return pass;
    }

    bool SdlGpuRendererBackend::ClearColorTexture(SDL_GPUTexture* texture, const Vec4& linearColor) {
        SDL_GPURenderPass* pass = BeginColorPass(texture, PassLoadOp::Clear, linearColor);
        if (!pass) {
            return false;
        }
        SDL_EndGPURenderPass(pass);
        return true;
    }

    bool SdlGpuRendererBackend::EnsureDrawPass() {
        if (_drawPass) {
            return true;
        }
        if (!_commands) {
            return false;
        }
        if (_gpuDevice->IsPassOpen()) {
            if (!_loggedDrawInGpuPass) {
                _loggedDrawInGpuPass = true;
                LOG_ERROR("SdlGpuRendererBackend: a 2D draw inside a pass of the GPU device is dropped (end the pass first)");
            }
            return false;
        }
        PassDesc desc;
        desc.colorLoadOp = PassLoadOp::Load;
        const std::expected<SdlGpuColorTarget, StringView> target = FindColorTarget(desc);
        ASSERT(target.has_value(), "a pass that names no target has one");
        _drawPass = BeginColorPass(target->texture, target->loadOp, target->clearColor);
        if (!_drawPass) {
            return false;
        }
        MarkWritten(target->renderTarget);
        _painterNeedsNewPass = true;
        return true;
    }

    void SdlGpuRendererBackend::EndDrawPass() {
        if (_drawPass) {
            SDL_EndGPURenderPass(_drawPass);
            _drawPass = nullptr;
        }
    }

    void SdlGpuRendererBackend::Present() {
        BE_PROFILE_SCOPE("SdlGpu::Present");
        Flush();
        if (_gpuDevice) {
            _gpuDevice->ClosePassAtPresent();
        }
        if (_boundTarget) {
            if (!_loggedBoundAtPresent) {
                _loggedBoundAtPresent = true;
                LOG_ERROR("SdlGpuRendererBackend: Present() found a render target still bound (SetRenderTarget() without UnsetRenderTarget()), it is unbound");
            }
            UnsetRenderTarget();
        }
        if (!_commands) {
            return;
        }
        EndDrawPass();
        if (!_backBufferWritten) {
            _backBufferWritten = ClearColorTexture(_backBuffer, _frameClearColor);
        }
        const bool wantsCapture = static_cast<bool>(_captureCallback);
        const bool copied = wantsCapture && RecordCapture();

        _gpuDevice->SubmitFrameGeometry();
        SDL_GPUFence* fence = SDL_SubmitGPUCommandBufferAndAcquireFence(_commands);
        _commands = nullptr;
        if (!fence) {
            LOG_ERROR("SdlGpuRendererBackend: submitting the frame failed: {}", SDL_GetError());
            AnswerCapture(std::unexpected(String("the frame was not submitted")));
            return;
        }
        _fences[_currentFrame] = fence;
        _currentFrame = (_currentFrame + 1) % kMaxFramesInFlight;

        // Last: the callback may call the renderer
        if (wantsCapture) {
            AnswerCapture(copied ? ReadCapture(fence) : CaptureResult(std::unexpected(String("the back buffer could not be copied"))));
        }
    }

    void SdlGpuRendererBackend::RequestCapture(CaptureCallback callback) {
        if (!_device) {
            if (callback) {
                callback(std::unexpected(String("the SDL GPU backend is not started")));
            }
            return;
        }
        // The new request is in place before the old callback runs, which may ask again
        CaptureCallback superseded = std::move(_captureCallback);
        _captureCallback = std::move(callback);
        if (superseded) {
            superseded(std::unexpected(String("the capture was replaced by a newer request")));
        }
    }

    bool SdlGpuRendererBackend::RecordCapture() {
        SDL_GPUCopyPass* pass = SDL_BeginGPUCopyPass(_commands);
        if (!pass) {
            LOG_ERROR("SdlGpuRendererBackend: cannot copy the back buffer: {}", SDL_GetError());
            return false;
        }
        SDL_GPUTextureRegion source{};
        source.texture = _backBuffer;
        source.w = _width;
        source.h = _height;
        source.d = 1;
        SDL_GPUTextureTransferInfo destination{};
        destination.transfer_buffer = _readback;
        SDL_DownloadFromGPUTexture(pass, &source, &destination);
        SDL_EndGPUCopyPass(pass);
        return true;
    }

    CaptureResult SdlGpuRendererBackend::ReadCapture(SDL_GPUFence* fence) {
        BE_PROFILE_SCOPE("SdlGpu::ReadCapture");
        if (!SDL_WaitForGPUFences(_device, true, &fence, 1)) {
            return std::unexpected(Format("the GPU did not finish the captured frame: {}", SDL_GetError()));
        }
        const void* mapped = SDL_MapGPUTransferBuffer(_device, _readback, false);
        if (!mapped) {
            return std::unexpected(Format("the captured picture cannot be read: {}", SDL_GetError()));
        }
        PixelBuffer image;
        image.width = _width;
        image.height = _height;
        image.rgba.resize(static_cast<size_t>(_width) * _height * kBytesPerPixel);
        std::memcpy(image.rgba.data(), mapped, image.rgba.size());
        SDL_UnmapGPUTransferBuffer(_device, _readback);
        return image;
    }

    void SdlGpuRendererBackend::AnswerCapture(CaptureResult result) {
        if (CaptureCallback callback = std::move(_captureCallback)) {
            callback(std::move(result));
        }
    }

    bool SdlGpuRendererBackend::PrepareDraw() {
        if (!EnsureDrawPass()) {
            return false;
        }
        const Optional<Rect> clip = GetClipRect();
        return !clip || ScissorInTarget(*clip, static_cast<uint32_t>(GetOutputWidth()), static_cast<uint32_t>(GetOutputHeight())).has_value();
    }

    bool SdlGpuRendererBackend::CanDrawTexture(const ITexture& texture) const {
        const auto* sdlTexture = dynamic_cast<const SdlGpuTexture*>(&texture);
        return sdlTexture != nullptr && sdlTexture->IsOwnedBy(_objects);
    }

    void SdlGpuRendererBackend::SubmitBatch(const RenderBatch& batch) {
        // A batch gathered when no pass can be opened is dropped like the draws made then
        if (!EnsureDrawPass()) {
            return;
        }
        const bool newPass = std::exchange(_painterNeedsNewPass, false);
        const auto width = static_cast<uint32_t>(GetOutputWidth());
        const auto height = static_cast<uint32_t>(GetOutputHeight());
        _gpuDevice->RecordInto2DPass({}, *_commands, *_drawPass, width, height, newPass, [this, &batch, width, height, newPass] {
            if (newPass) {
                _painter.NewPass(width, height, true);  // every colour target here is sRGB
            }
            _painter.Draw(*this, *_gpuDevice, batch, GetClipRect());
        });
    }

    IGpuDevice* SdlGpuRendererBackend::GetGpuDevice() {
        return _gpuDevice.Get();
    }

    String SdlGpuRendererBackend::GetNoGpuDeviceReason() const {
        return String("the SDL GPU backend is not started");
    }

    std::expected<SdlGpuColorTarget, StringView> SdlGpuRendererBackend::FindColorTarget(const PassDesc& desc) const {
        SdlGpuRenderTarget* renderTarget = _boundTarget.Get();
        if (desc.target) {
            renderTarget = dynamic_cast<SdlGpuRenderTarget*>(desc.target);
            if (renderTarget == nullptr || !renderTarget->IsOwnedBy(_objects)) {
                return std::unexpected(StringView("the target of the pass is not a render target of this backend"));
            }
        }
        SdlGpuColorTarget target;
        target.renderTarget = renderTarget;
        target.texture = renderTarget ? renderTarget->GetSdlTexture() : _backBuffer;
        target.width = renderTarget ? renderTarget->GetWidth() : _width;
        target.height = renderTarget ? renderTarget->GetHeight() : _height;
        target.loadOp = desc.colorLoadOp;
        target.clearColor = ColorToLinear(desc.clearColor);
        // There is nothing to load from a target nothing has written, nor from a back buffer nothing has written in this frame, which has the
        // frame's colour to start from
        const bool written = renderTarget ? renderTarget->IsWritten() : _backBufferWritten;
        if (desc.colorLoadOp == PassLoadOp::Load && !written) {
            target.loadOp = PassLoadOp::Clear;
            if (!renderTarget) {
                target.clearColor = _frameClearColor;
            }
        }
        return target;
    }

    IntrusivePtr<ITexture> SdlGpuRendererBackend::CreateTexture(const uint8_t* rgba, uint32_t width, uint32_t height, TextureMips mips) {
        if (!_device) {
            return {};
        }
        return SdlGpuTexture::Create(*this, *_device, _objects, rgba, width, height, mips);
    }

    IntrusivePtr<IRenderTarget> SdlGpuRendererBackend::CreateRenderTarget(uint32_t width, uint32_t height) {
        if (!_device) {
            return {};
        }
        return SdlGpuRenderTarget::Create(*_device, _objects, width, height);
    }

    void SdlGpuRendererBackend::SetRenderTarget(IRenderTarget* target) {
        BE_PROFILE_SCOPE("SdlGpu::SetRenderTarget");
        Flush();
        // The colour of a Clear() is for this binding even when it is dropped: it must not wait for a later one of another target
        const Vec4 clearColor = _targetClearColor.value_or(kOpaqueBlack);
        _targetClearColor.reset();
        if (!_commands) {
            return;
        }
        if (_gpuDevice && _gpuDevice->IsPassOpen()) {
            LOG_ERROR("SdlGpuRendererBackend: SetRenderTarget() inside a pass of the GPU device does nothing (end the pass first)");
            return;
        }
        auto* sdlTarget = dynamic_cast<SdlGpuRenderTarget*>(target);
        if (sdlTarget == nullptr || !sdlTarget->IsOwnedBy(_objects)) {
            LOG_ERROR("SdlGpuRendererBackend: SetRenderTarget() got no render target of this backend");
            return;
        }
        EndDrawPass();
        _boundTarget = IntrusivePtr<SdlGpuRenderTarget>(sdlTarget);
        if (ClearColorTexture(sdlTarget->GetSdlTexture(), clearColor)) {
            sdlTarget->MarkWritten();
        }
    }

    void SdlGpuRendererBackend::UnsetRenderTarget() {
        Flush();
        if (_boundTarget && _gpuDevice && _gpuDevice->IsPassOpen()) {
            LOG_ERROR("SdlGpuRendererBackend: UnsetRenderTarget() inside a pass of the GPU device (end the pass first); the target is unbound");
        }
        EndDrawPass();
        _boundTarget = {};
    }

}  // namespace BECore
