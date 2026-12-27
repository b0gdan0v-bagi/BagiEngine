#include "SdlGpuRendererBackend.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/MainWindow/IMainWindow.h>
#include <BECore/Memory/MemTag.h>
#include <BECore/Profiler/FrameStats/FrameStatsCollector.h>
#include <BECore/Renderer/Gpu/GpuValidation.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <CoreSDL/ImageFile.h>
#include <CoreSDL/SDLMainWindow.h>
#include <CoreSDL/ScopedHint.h>
#include <CoreSdlGpu/SdlGpuFormats.h>
#include <CoreSdlGpu/SdlGpuShaderTable.h>
#include <CoreSdlGpu/SdlGpuSwapchainPolicy.h>
#include <CoreSdlGpu/SdlGpuTexture.h>
#include <Events/ApplicationEvents.h>
#include <Events/RenderEvents.h>
#include <Generated/SdlGpuRendererBackend.gen.hpp>
#include <SDL3/SDL_gpu.h>
#include <SDL3/SDL_hints.h>
#include <SDL3/SDL_init.h>
#include <SDL3/SDL_platform_defines.h>

namespace BECore {

    namespace {

        constexpr uint8_t kOpaqueAlpha = 255;
        // A game in a window pays for SDL's debug mode only in a build with asserts
#if defined(NDEBUG)
        constexpr bool kWindowDebugMode = false;
#else
        constexpr bool kWindowDebugMode = true;
#endif
#if defined(SDL_PLATFORM_APPLE)
        constexpr SdlGpuDriver kWindowDriver = SdlGpuDriver::Metal;
#else
        constexpr SdlGpuDriver kWindowDriver = SdlGpuDriver::Vulkan;
#endif
        // A minimized window skips its frames; this sleep keeps the loop from spinning at full speed meanwhile
        constexpr uint32_t kMinimizedSleepMs = 16;
        // The same after a back buffer that could not be made, so that a lasting failure does not log at every frame
        constexpr uint32_t kResizeFailedSleepMs = 100;
        // What a target is cleared with when no Clear() named a colour
        const Vec4 kOpaqueBlack{0.0f, 0.0f, 0.0f, 1.0f};
#if !defined(SDL_PLATFORM_APPLE)
        constexpr const char* kOffscreenVideoDriver = "offscreen";
#endif

    }  // namespace

    const char* SdlGpuRendererBackend::DriverName(SdlGpuDriver driver) {
        return driver == SdlGpuDriver::Metal ? "metal" : "vulkan";
    }

    const char* SdlGpuRendererBackend::GetDriverName() const {
        return _device ? SDL_GetGPUDeviceDriver(_device) : "";
    }

    bool SdlGpuRendererBackend::Initialize(IMainWindow& window) {
        BE_PROFILE_SCOPE("SdlGpu::Initialize");
        if (_device) {
            LOG_ERROR("SdlGpuRendererBackend: already started");
            return false;
        }
        auto* sdlWindow = dynamic_cast<SDLMainWindow*>(&window);
        if (!sdlWindow || sdlWindow->IsHeadless() || !sdlWindow->GetSDLWindow()) {
            LOG_ERROR("SdlGpuRendererBackend: it needs an SDL window that is not headless");
            return false;
        }
        SDL_Window* nativeWindow = sdlWindow->GetSDLWindow();
        if (!StartVideo()) {
            LOG_ERROR("SdlGpuRendererBackend: no video system for the window: {}", SDL_GetError());
            return false;
        }
        if (const std::expected<void, SdlGpuError> device = CreateDevice(kWindowDriver, kWindowDebugMode); !device) {
            if (device.error() == SdlGpuError::NoDriver) {
                LOG_ERROR("SdlGpuRendererBackend: SDL offers no {} device: {}", DriverName(kWindowDriver), SDL_GetError());
            }
            Destroy();
            return false;
        }

        // A window that starts minimized may have no pixels yet, so the configured size stands in until its first frame
        int width = 0;
        int height = 0;
        SDL_GetWindowSizeInPixels(nativeWindow, &width, &height);
        if (width <= 0 || height <= 0) {
            const float density = window.GetPixelDensity();
            width = std::max(static_cast<int>(std::lround(static_cast<float>(window.GetWidth()) * density)), 1);
            height = std::max(static_cast<int>(std::lround(static_cast<float>(window.GetHeight()) * density)), 1);
        }
        if (!ClaimWindow(*nativeWindow) || !CreateFrameResources(static_cast<uint32_t>(width), static_cast<uint32_t>(height))) {
            Destroy();
            return false;
        }

        Subscribe<RenderEvents::RenderPresentEvent, &SdlGpuRendererBackend::Present>(this);
        Subscribe<ApplicationEvents::ApplicationCleanUpEvent, &SdlGpuRendererBackend::Destroy>(this);
        Subscribe<RenderEvents::ImGuiInitEvent, &SdlGpuRendererBackend::OnImGuiInit>(this);
        Subscribe<RenderEvents::ImGuiShutdownEvent, &SdlGpuRendererBackend::OnImGuiShutdown>(this);
        Subscribe<RenderEvents::ImGuiNewFrameEvent, &SdlGpuRendererBackend::OnImGuiNewFrame>(this);
        Subscribe<RenderEvents::ImGuiRenderEvent, &SdlGpuRendererBackend::OnImGuiRender>(this);

        LOG_INFO("SdlGpuRendererBackend: Initialized on {}, {} x {}", GetDriverName(), width, height);
        return true;
    }

    std::expected<void, SdlGpuError> SdlGpuRendererBackend::InitializeOffscreen(uint32_t width, uint32_t height, SdlGpuDriver driver, bool debugMode) {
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
        if (const std::expected<void, SdlGpuError> device = CreateDevice(driver, debugMode); !device) {
            if (device.error() == SdlGpuError::NoDriver) {
                LOG_INFO("SdlGpuRendererBackend: SDL offers no {} device: {}", DriverName(driver), SDL_GetError());
            }
            Destroy();
            return device;
        }
        if (!CreateFrameResources(width, height)) {
            Destroy();
            return std::unexpected(SdlGpuError::Failed);
        }
        LOG_INFO("SdlGpuRendererBackend: Initialized offscreen on {}, {} x {}", GetDriverName(), width, height);
        return {};
    }

    std::expected<void, SdlGpuError> SdlGpuRendererBackend::CreateDevice(SdlGpuDriver driver, bool debugMode) {
        const SDL_GPUShaderFormat format = SdlGpuShaderFormatOf(driver);
        if (!SDL_GPUSupportsShaderFormats(format, DriverName(driver))) {
            return std::unexpected(SdlGpuError::NoDriver);
        }
        _device = SDL_CreateGPUDevice(format, debugMode, DriverName(driver));
        if (!_device) {
            LOG_ERROR("SdlGpuRendererBackend: cannot make a {} device: {}", DriverName(driver), SDL_GetError());
            return std::unexpected(SdlGpuError::Failed);
        }
        _objects.Initialize(*_device);
        _driver = driver;
        return {};
    }

    bool SdlGpuRendererBackend::CreateFrameResources(uint32_t width, uint32_t height) {
        if (!CreateBackBuffer(width, height) || !CreateGpuDevice()) {
            return false;
        }
        SetBatchingEnabled(true);
        return true;
    }

    bool SdlGpuRendererBackend::ClaimWindow(SDL_Window& window) {
        if (!SDL_ClaimWindowForGPUDevice(_device, &window)) {
            LOG_ERROR("SdlGpuRendererBackend: cannot claim the window: {}", SDL_GetError());
            return false;
        }
        _window = &window;
        if (!SDL_WindowSupportsGPUSwapchainComposition(_device, _window, SdlGpuSwapchainPolicy::kComposition)) {
            LOG_ERROR("SdlGpuRendererBackend: the window has no linear sRGB swapchain");
            return false;
        }
        const SDL_GPUPresentMode presentMode = SdlGpuSwapchainPolicy::ChoosePresentMode(SDL_WindowSupportsGPUPresentMode(_device, _window, SDL_GPU_PRESENTMODE_IMMEDIATE),
                                                                                        SDL_WindowSupportsGPUPresentMode(_device, _window, SDL_GPU_PRESENTMODE_MAILBOX), _uncapped);
        if (!SDL_SetGPUSwapchainParameters(_device, _window, SdlGpuSwapchainPolicy::kComposition, presentMode)) {
            LOG_ERROR("SdlGpuRendererBackend: cannot set up the swapchain: {}", SDL_GetError());
            return false;
        }
        _presentMode = static_cast<uint32_t>(presentMode);
        return true;
    }

    bool SdlGpuRendererBackend::StartVideo() {
        const bool running = (SDL_WasInit(SDL_INIT_VIDEO) & SDL_INIT_VIDEO) != 0;
        // The hints are read while the subsystem starts, so they matter only when nothing has started it
        Optional<ScopedHint> hint;
        Optional<ScopedHint> screenSaver;
        if (!running) {
            // SDL forbids the display to sleep otherwise, and an offscreen run shows nothing
            screenSaver.emplace(SDL_HINT_VIDEO_ALLOW_SCREENSAVER, kHintEnabled);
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
        // Sampled by the copy into the swapchain
        texture.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
        texture.width = width;
        texture.height = height;
        texture.layer_count_or_depth = 1;
        texture.num_levels = 1;
        texture.sample_count = SDL_GPU_SAMPLECOUNT_1;
        SDL_GPUTexture* backBuffer = SDL_CreateGPUTexture(_device, &texture);
        if (!backBuffer) {
            LOG_ERROR("SdlGpuRendererBackend: cannot make the back buffer: {}", SDL_GetError());
            return false;
        }

        ReleaseBackBuffer();
        _backBuffer = backBuffer;
        _width = width;
        _height = height;
        return true;
    }

    void SdlGpuRendererBackend::ReleaseBackBuffer() {
        if (_backBuffer) {
            SDL_ReleaseGPUTexture(_device, _backBuffer);
            _backBuffer = nullptr;
        }
    }

    bool SdlGpuRendererBackend::FollowWindow() {
        int width = 0;
        int height = 0;
        SDL_GetWindowSizeInPixels(_window, &width, &height);
        // A minimized window may keep its size (macOS), so the flag is asked too
        if ((SDL_GetWindowFlags(_window) & SDL_WINDOW_MINIMIZED) != 0 || width <= 0 || height <= 0) {
            SDL_Delay(kMinimizedSleepMs);
            return false;
        }
        const auto pixelWidth = static_cast<uint32_t>(width);
        const auto pixelHeight = static_cast<uint32_t>(height);
        if (pixelWidth == _width && pixelHeight == _height) {
            return true;
        }
        if (!CreateBackBuffer(pixelWidth, pixelHeight)) {
            SDL_Delay(kResizeFailedSleepMs);
            return false;
        }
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
            // Before the device, which its textures and pipelines are made on
            ShutdownImGui();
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
            _capture.target = {};
            SDL_WaitForGPUIdle(_device);
            for (SDL_GPUFence*& fence : _fences) {
                if (fence) {
                    SDL_ReleaseGPUFence(_device, fence);
                    fence = nullptr;
                }
            }
            ReleaseBackBuffer();
            _objects.Destroy();
            if (_window) {
                SDL_ReleaseWindowFromGPUDevice(_device, _window);
                _window = nullptr;
            }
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
        _loggedSetTargetInGpuPass = false;
        _loggedUnsetTargetInGpuPass = false;
        _frameFailures = {};
        _loggedAcquireFailure = false;
        _targetClearColor.reset();
        _loggedBoundAtPresent = false;

        // Last: the callback may call the renderer
        _capture.Answer(std::unexpected(String("the renderer was destroyed before the capture was taken")));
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
        const FrameStatsCollector::StageScope waitStage(CoreManager::GetFrameStats(), FrameStage::Wait);
        if (!SDL_WaitForGPUFences(_device, true, &fence, 1) && _frameFailures.Fail()) {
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
            if (_window && !FollowWindow()) {
                return;
            }
            _frameFailures.BeginFrame();
            WaitForSlot(_currentFrame);
            {
                BE_MEM_TAG(Driver);
                _commands = SDL_AcquireGPUCommandBuffer(_device);
            }
            if (!_commands) {
                if (_frameFailures.Fail()) {
                    LOG_ERROR("SdlGpuRendererBackend: no command buffer for the frame: {}", SDL_GetError());
                }
                return;
            }
            _backBufferWritten = false;
            _recordedTargetPass = false;
            _gpuDevice->BeginFrame();
        }
        _frameClearColor = ColorToLinear(clearColor);
        _frameClear = clearColor;
    }

    void SdlGpuRendererBackend::EndFrame() {
        Flush();
    }

    void SdlGpuRendererBackend::Clear(const Color& color) {
        Flush();
        _targetClearColor = ColorToLinear(color);
        _pendingClear = color;
    }

    Color SdlGpuRendererBackend::GetOutputClearColor() const {
        return _boundTarget ? _boundClear : _frameClear;
    }

    SDL_GPURenderPass* SdlGpuRendererBackend::BeginColorPass(SDL_GPUTexture* texture, PassLoadOp loadOp, const Vec4& linearColor) {
        SDL_GPUColorTargetInfo target{};
        target.texture = texture;
        target.clear_color = SDL_FColor{linearColor.x, linearColor.y, linearColor.z, linearColor.w};
        target.load_op = loadOp == PassLoadOp::Load ? SDL_GPU_LOADOP_LOAD : SDL_GPU_LOADOP_CLEAR;
        target.store_op = SDL_GPU_STOREOP_STORE;
        SDL_GPURenderPass* pass = nullptr;
        {
            BE_MEM_TAG(Driver);
            pass = SDL_BeginGPURenderPass(_commands, &target, 1, nullptr);
        }
        if (!pass && _frameFailures.Fail()) {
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

    void SdlGpuRendererBackend::SubmitOffscreenPart() {
        if (!_commands || !_recordedTargetPass) {
            return;
        }
        BE_PROFILE_SCOPE("SdlGpu::SubmitOffscreenPart");
        EndDrawPass();
        _gpuDevice->SubmitFrameGeometry();
        // No fence: the one of the frame's last submit covers what the device was given before it. The swapchain is acquired only in Present(),
        // so the command buffer given up here holds no image
        bool submitted = false;
        {
            BE_MEM_TAG(Driver);
            submitted = SDL_SubmitGPUCommandBuffer(_commands);
        }
        if (!submitted && _frameFailures.Fail()) {
            LOG_ERROR("SdlGpuRendererBackend: submitting the offscreen part of the frame failed: {}", SDL_GetError());
        }
        {
            BE_MEM_TAG(Driver);
            _commands = SDL_AcquireGPUCommandBuffer(_device);
        }
        if (!_commands && _frameFailures.Fail()) {
            LOG_ERROR("SdlGpuRendererBackend: no command buffer for the rest of the frame: {}", SDL_GetError());
        }
        _recordedTargetPass = false;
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
        Optional<std::expected<CaptureCopy, String>> capture;
        if (_capture.callback) {
            capture = RecordCapture();
        }
        if (_window) {
            BlitToSwapchain();
        }

        _gpuDevice->SubmitFrameGeometry();
        SDL_GPUFence* fence = nullptr;
        {
            BE_MEM_TAG(Driver);
            fence = SDL_SubmitGPUCommandBufferAndAcquireFence(_commands);
        }
        _commands = nullptr;
        if (!fence) {
            if (_frameFailures.Fail()) {
                LOG_ERROR("SdlGpuRendererBackend: submitting the frame failed: {}", SDL_GetError());
            }
            if (capture && capture->has_value()) {
                SDL_ReleaseGPUTransferBuffer(_device, (*capture)->buffer);
            }
            _capture.Answer(std::unexpected(String("the frame was not submitted")));
            return;
        }
        _frameFailures.Submit();
        _fences[_currentFrame] = fence;
        _currentFrame = (_currentFrame + 1) % kMaxFramesInFlight;

        // Last: the callback may call the renderer
        if (capture) {
            _capture.Answer(capture->has_value() ? ReadCapture(**capture, fence) : CaptureResult(std::unexpected(capture->error())));
        }
    }

    void SdlGpuRendererBackend::BlitToSwapchain() {
        SDL_GPUTexture* swapchain = nullptr;
        Uint32 width = 0;
        Uint32 height = 0;
        bool acquired = false;
        {
            BE_PROFILE_SCOPE("SdlGpu::AcquireSwapchain");
            // Where vsync and a busy GPU block the thread
            const FrameStatsCollector::StageScope waitStage(CoreManager::GetFrameStats(), FrameStage::Wait);
            acquired = SDL_WaitAndAcquireGPUSwapchainTexture(_commands, _window, &swapchain, &width, &height);
        }
        if (!acquired) {
            if (!_loggedAcquireFailure) {
                _loggedAcquireFailure = true;
                LOG_ERROR("SdlGpuRendererBackend: no image of the swapchain, the window keeps its picture: {}", SDL_GetError());
            }
            return;
        }
        _loggedAcquireFailure = false;
        if (!swapchain) {
            return;  // not an error: the window shows nothing just now
        }
        SDL_GPUBlitInfo blit{};
        blit.source.texture = _backBuffer;
        blit.source.w = _width;
        blit.source.h = _height;
        blit.destination.texture = swapchain;
        blit.destination.w = width;
        blit.destination.h = height;
        blit.load_op = SDL_GPU_LOADOP_DONT_CARE;
        // The sizes differ only while a resize is on its way to the back buffer
        blit.filter = width == _width && height == _height ? SDL_GPU_FILTER_NEAREST : SDL_GPU_FILTER_LINEAR;
        BE_MEM_TAG(Driver);
        SDL_BlitGPUTexture(_commands, &blit);
    }

    void SdlGpuRendererBackend::RequestCapture(CaptureCallback callback) {
        if (!_device) {
            if (callback) {
                callback(std::unexpected(String("the SDL GPU backend is not started")));
            }
            return;
        }
        _capture.Replace(std::move(callback), {});
    }

    void SdlGpuRendererBackend::RequestTargetCapture(IntrusivePtr<IRenderTarget> target, CaptureCallback callback) {
        const auto* sdlTarget = dynamic_cast<const SdlGpuRenderTarget*>(target.Get());
        // IsOwnedBy() also refuses a target of an earlier start, whose texture is gone
        if (!_device || !sdlTarget || !sdlTarget->IsOwnedBy(_objects)) {
            if (callback) {
                callback(std::unexpected(String("the capture needs a live render target of this renderer")));
            }
            return;
        }
        if (sdlTarget->GetColorFormat() != ColorFormat::Output) {
            // The read-back is of four bytes a pixel
            if (callback) {
                callback(std::unexpected(String("the capture reads a target of CreateRenderTarget(), not one of another colour format")));
            }
            return;
        }
        _capture.Replace(std::move(callback), std::move(target));
    }

    std::expected<SdlGpuRendererBackend::CaptureCopy, String> SdlGpuRendererBackend::RecordCapture() {
        const auto* target = static_cast<const SdlGpuRenderTarget*>(_capture.target.Get());
        if (target && !target->IsWritten()) {
            return std::unexpected(String("nothing has drawn into the render target"));
        }
        CaptureCopy copy;
        copy.width = target ? target->GetWidth() : _width;
        copy.height = target ? target->GetHeight() : _height;
        // What the alpha of a window's picture holds is not on the screen: the window is opaque. A target keeps its own
        copy.opaque = !target && _window;

        SDL_GPUTransferBufferCreateInfo download{};
        download.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
        download.size = static_cast<Uint32>(static_cast<size_t>(copy.width) * copy.height * kBytesPerPixel);
        copy.buffer = SDL_CreateGPUTransferBuffer(_device, &download);
        if (!copy.buffer) {
            return std::unexpected(Format("there is no memory for the captured picture: {}", SDL_GetError()));
        }
        SDL_GPUCopyPass* pass = SDL_BeginGPUCopyPass(_commands);
        if (!pass) {
            SDL_ReleaseGPUTransferBuffer(_device, copy.buffer);
            return std::unexpected(Format("the picture cannot be copied: {}", SDL_GetError()));
        }
        SDL_GPUTextureRegion source{};
        source.texture = target ? target->GetSdlTexture() : _backBuffer;
        source.w = copy.width;
        source.h = copy.height;
        source.d = 1;
        SDL_GPUTextureTransferInfo destination{};
        destination.transfer_buffer = copy.buffer;
        SDL_DownloadFromGPUTexture(pass, &source, &destination);
        SDL_EndGPUCopyPass(pass);
        return copy;
    }

    CaptureResult SdlGpuRendererBackend::ReadCapture(const CaptureCopy& copy, SDL_GPUFence* fence) {
        BE_PROFILE_SCOPE("SdlGpu::ReadCapture");
        const bool finished = SDL_WaitForGPUFences(_device, true, &fence, 1);
        const void* mapped = finished ? SDL_MapGPUTransferBuffer(_device, copy.buffer, false) : nullptr;
        if (!mapped) {
            String reason = Format("{}: {}", finished ? "the captured picture cannot be read" : "the GPU did not finish the captured frame", SDL_GetError());
            SDL_ReleaseGPUTransferBuffer(_device, copy.buffer);
            return std::unexpected(std::move(reason));
        }
        PixelBuffer image;
        image.width = copy.width;
        image.height = copy.height;
        image.rgba.resize(static_cast<size_t>(copy.width) * copy.height * kBytesPerPixel);
        std::memcpy(image.rgba.data(), mapped, image.rgba.size());
        SDL_UnmapGPUTransferBuffer(_device, copy.buffer);
        SDL_ReleaseGPUTransferBuffer(_device, copy.buffer);
        if (copy.opaque) {
            for (size_t alpha = kBytesPerPixel - 1; alpha < image.rgba.size(); alpha += kBytesPerPixel) {
                image.rgba[alpha] = kOpaqueAlpha;
            }
        }
        return image;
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

    std::expected<PixelBuffer, String> SdlGpuRendererBackend::DecodeImage(Span<const uint8_t> encoded, uint32_t maxSide) {
        return DecodePngOrJpegImage(encoded, maxSide);
    }

    ImageDecodeFunction SdlGpuRendererBackend::GetPoolImageDecoder() const {
        return &DecodePngOrJpegImage;
    }

    IntrusivePtr<ITexture> SdlGpuRendererBackend::CreateTexture(const uint8_t* rgba, uint32_t width, uint32_t height, TextureMips mips) {
        if (!_device) {
            return {};
        }
        return SdlGpuTexture::Create(*this, *_device, _objects, TexturePaths::memory, rgba, width, height, mips, TexelContent::Color);
    }

    IntrusivePtr<ITexture> SdlGpuRendererBackend::CreateFileTexture(PoolString path, const uint8_t* rgba, const MipChain& chain) {
        if (!_device) {
            return {};
        }
        return SdlGpuTexture::Create(*this, *_device, _objects, path, rgba, chain, TexelContent::Color);
    }

    IntrusivePtr<ITexture> SdlGpuRendererBackend::CreateFileTexture(PoolString path, const BlockImage& blocks) {
        if (!_device) {
            return {};
        }
        return SdlGpuTexture::Create(*this, *_device, _objects, path, blocks);
    }

    bool SdlGpuRendererBackend::SamplesBlockFormat(TextureBlockFormat format) const {
        const Optional<SDL_GPUTextureFormat> sdlFormat = ToSdlGpuBlockFormat(format);
        return _device && sdlFormat && SDL_GPUTextureSupportsFormat(_device, *sdlFormat, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_SAMPLER);
    }

    Optional<TextureBlockFormat> SdlGpuRendererBackend::GetSampledBlockFormat() const {
        return PickBlockFormat([this](TextureBlockFormat format) { return SamplesBlockFormat(format); });
    }

    IntrusivePtr<ITexture> SdlGpuRendererBackend::CreateDataTexture(const uint8_t* rgba, uint32_t width, uint32_t height) {
        if (!_device) {
            return {};
        }
        return SdlGpuTexture::Create(*this, *_device, _objects, TexturePaths::memory, rgba, width, height, TextureMips::Full(), TexelContent::Data);
    }

    IntrusivePtr<ITexture> SdlGpuRendererBackend::CreateHdrTexture(const HdrImage& image) {
        if (!_device) {
            return {};
        }
        return SdlGpuTexture::Create(*this, *_device, _objects, TexturePaths::memory, image);
    }

    IntrusivePtr<IRenderTarget> SdlGpuRendererBackend::CreateRenderTarget(uint32_t width, uint32_t height) {
        if (!_device) {
            return {};
        }
        return SdlGpuRenderTarget::Create(*_device, _objects, width, height);
    }

    IntrusivePtr<IRenderTarget> SdlGpuRendererBackend::CreateColorTarget(uint32_t width, uint32_t height, ColorFormat format) {
        if (!_device || !_gpuDevice || !_gpuDevice->SupportsColorFormat(format)) {
            return {};
        }
        return SdlGpuRenderTarget::Create(*_device, _objects, width, height, format);
    }

    void SdlGpuRendererBackend::SetRenderTarget(IRenderTarget* target) {
        BE_PROFILE_SCOPE("SdlGpu::SetRenderTarget");
        Flush();
        // The colour of a Clear() is for this binding even when it is dropped: it must not wait for a later one of another target
        const Vec4 clearColor = _targetClearColor.value_or(kOpaqueBlack);
        _targetClearColor.reset();
        _boundClear = _pendingClear;
        _pendingClear = Color{0, 0, 0, 255};
        if (!_commands) {
            return;
        }
        if (_gpuDevice && _gpuDevice->IsPassOpen()) {
            if (!_loggedSetTargetInGpuPass) {
                _loggedSetTargetInGpuPass = true;
                LOG_ERROR("SdlGpuRendererBackend: SetRenderTarget() inside a pass of the GPU device does nothing (end the pass first)");
            }
            return;
        }
        auto* sdlTarget = dynamic_cast<SdlGpuRenderTarget*>(target);
        if (sdlTarget == nullptr || !sdlTarget->IsOwnedBy(_objects)) {
            LOG_ERROR("SdlGpuRendererBackend: SetRenderTarget() got no render target of this backend");
            return;
        }
        if (sdlTarget->GetColorFormat() != ColorFormat::Output) {
            // The 2D pipelines are made for the back buffer's format, and a pass of another one cannot draw them
            LOG_ERROR("SdlGpuRendererBackend: SetRenderTarget() takes a target of CreateRenderTarget(), not one of another colour format; the call does nothing");
            return;
        }
        EndDrawPass();
        _boundTarget = IntrusivePtr<SdlGpuRenderTarget>(sdlTarget);
        if (ClearColorTexture(sdlTarget->GetSdlTexture(), clearColor)) {
            MarkWritten(sdlTarget);
        }
    }

    void SdlGpuRendererBackend::UnsetRenderTarget() {
        Flush();
        if (_boundTarget && _gpuDevice && _gpuDevice->IsPassOpen() && !_loggedUnsetTargetInGpuPass) {
            _loggedUnsetTargetInGpuPass = true;
            LOG_ERROR("SdlGpuRendererBackend: UnsetRenderTarget() inside a pass of the GPU device (end the pass first); the target is unbound");
        }
        EndDrawPass();
        _boundTarget = {};
    }

}  // namespace BECore
