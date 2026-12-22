#include "WebGpuRendererBackend.h"

#include <BECore/Logger/LogEvent.h>
#include <BECore/MainWindow/IMainWindow.h>
#include <BECore/Renderer/MipChain.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <CoreSDL/ImageFile.h>
#include <CoreSDL/SDLMainWindow.h>
#include <CoreWebGpu/WebGpuPageDevice.h>
#include <CoreWebGpu/WebGpuTexture.h>
#include <Events/ApplicationEvents.h>
#include <Events/RenderEvents.h>
#include <Generated/WebGpuRendererBackend.gen.hpp>
#include <SDL3/SDL_hints.h>
#include <SDL3/SDL_video.h>
#include <emscripten/emscripten.h>

namespace BECore {

    namespace {

        // The one SDL takes for its window (SDL_HINT_EMSCRIPTEN_CANVAS_SELECTOR)
        constexpr const char* kDefaultCanvasSelector = "#canvas";
        constexpr WGPUTextureFormat kBackBufferFormat = WGPUTextureFormat_RGBA8UnormSrgb;
        // Far above what a browser takes to map a copy, a few frames: past it the capture is lost
        constexpr uint32_t kCaptureDelayFrames = 60;
        // How long WaitIdle() yields to the browser between two looks
        constexpr unsigned kWaitSliceMs = 1;
        // What a target bound without a Clear() before it starts with
        const Vec4 kOpaqueBlack{0.0f, 0.0f, 0.0f, 1.0f};

        void OnWorkDone(WGPUQueueWorkDoneStatus /*status*/, WGPUStringView /*message*/, void* done, void* /*unused*/) {
            *static_cast<bool*>(done) = true;
        }

        WGPUFeatureName BlockFeature(TextureBlockFormat format) {
            switch (format) {
                case TextureBlockFormat::Astc4x4:
                    return WGPUFeatureName_TextureCompressionASTC;
                case TextureBlockFormat::Bc7:
                    return WGPUFeatureName_TextureCompressionBC;
                case TextureBlockFormat::Etc2Rgba8:
                    return WGPUFeatureName_TextureCompressionETC2;
            }
            return WGPUFeatureName_Force32;
        }

        // A pass that only clears
        void ClearColorView(WGPUCommandEncoder encoder, WGPUTextureView view, const Vec4& color) {
            WGPURenderPassColorAttachment attachment = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
            attachment.view = view;
            attachment.loadOp = WGPULoadOp_Clear;
            attachment.storeOp = WGPUStoreOp_Store;
            attachment.clearValue = {color.x, color.y, color.z, color.w};
            WGPURenderPassDescriptor descriptor = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
            descriptor.colorAttachmentCount = 1;
            descriptor.colorAttachments = &attachment;
            const WebGpuRenderPassPtr pass(wgpuCommandEncoderBeginRenderPass(encoder, &descriptor));
            wgpuRenderPassEncoderEnd(pass.get());
        }

    }  // namespace

    bool WebGpuRendererBackend::Initialize(IMainWindow& window) {
        BE_PROFILE_SCOPE("WebGpu::Initialize");
        if (_device) {
            LOG_ERROR("WebGpuRendererBackend: already started");
            return false;
        }
        auto* sdlWindow = dynamic_cast<SDLMainWindow*>(&window);
        if (!sdlWindow || sdlWindow->IsHeadless() || !sdlWindow->GetSDLWindow()) {
            LOG_ERROR("WebGpuRendererBackend: it needs an SDL window that is not headless");
            return false;
        }
        SDL_Window* nativeWindow = sdlWindow->GetSDLWindow();
        int width = 0;
        int height = 0;
        SDL_GetWindowSizeInPixels(nativeWindow, &width, &height);
        const auto pixelWidth = static_cast<uint32_t>(std::max(width, 1));
        const auto pixelHeight = static_cast<uint32_t>(std::max(height, 1));
        const char* selector = SDL_GetHint(SDL_HINT_EMSCRIPTEN_CANVAS_SELECTOR);
        // The canvas last: once it has given this context a fallback renderer cannot have it
        if (!CreateDevice() || !CreateBackBuffer(pixelWidth, pixelHeight) || !_canvas.Create(_instance.get(), _device.get(), selector ? selector : kDefaultCanvasSelector, pixelWidth, pixelHeight)) {
            Destroy();
            return false;
        }
        _canvas.SetSource(_backBufferView.get());
        _window = nativeWindow;

        Subscribe<RenderEvents::RenderPresentEvent, &WebGpuRendererBackend::Present>(this);
        Subscribe<ApplicationEvents::ApplicationCleanUpEvent, &WebGpuRendererBackend::Destroy>(this);

        LOG_INFO("WebGpuRendererBackend: Initialized, {} x {}", _width, _height);
        return true;
    }

    bool WebGpuRendererBackend::InitializeOffscreen(uint32_t width, uint32_t height) {
        BE_PROFILE_SCOPE("WebGpu::InitializeOffscreen");
        if (_device) {
            LOG_ERROR("WebGpuRendererBackend: already started");
            return false;
        }
        if (!CreateDevice() || !CreateBackBuffer(width, height)) {
            Destroy();
            return false;
        }
        LOG_INFO("WebGpuRendererBackend: Initialized offscreen, {} x {}", width, height);
        return true;
    }

    bool WebGpuRendererBackend::CreateDevice() {
        _instance.reset(wgpuCreateInstance(nullptr));
        _device.reset(_instance ? ImportWebGpuPageDevice(_instance.get()) : nullptr);
        if (!_device) {
            LOG_WARNING("WebGpuRendererBackend: no WebGPU device: {}", GetWebGpuPageDeviceReason());
            return false;
        }
        _queue.reset(wgpuDeviceGetQueue(_device.get()));
        WGPULimits limits = WGPU_LIMITS_INIT;
        if (wgpuDeviceGetLimits(_device.get(), &limits) != WGPUStatus_Success) {
            LOG_WARNING("WebGpuRendererBackend: the device does not tell its limits");
            return false;
        }
        _maxTextureSide = limits.maxTextureDimension2D;
        for (const TextureBlockFormat format : EnumUtils<TextureBlockFormat>::Values()) {
            _blockFormats[static_cast<size_t>(format)] = wgpuDeviceHasFeature(_device.get(), BlockFeature(format)) != 0;
        }
        return true;
    }

    bool WebGpuRendererBackend::CreateBackBuffer(uint32_t width, uint32_t height) {
        if (width == 0 || height == 0 || width > _maxTextureSide || height > _maxTextureSide) {
            LOG_ERROR("WebGpuRendererBackend: cannot make a back buffer of {} x {}", width, height);
            return false;
        }
        WGPUTextureDescriptor descriptor = WGPU_TEXTURE_DESCRIPTOR_INIT;
        descriptor.usage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_TextureBinding | WGPUTextureUsage_CopySrc;
        descriptor.size = {width, height, 1};
        descriptor.format = kBackBufferFormat;
        _backBuffer.reset(wgpuDeviceCreateTexture(_device.get(), &descriptor));
        _backBufferView.reset(wgpuTextureCreateView(_backBuffer.get(), nullptr));
        _width = width;
        _height = height;
        return true;
    }

    void WebGpuRendererBackend::Destroy() {
        // The open batch is not submitted
        DiscardBatch();
        // Taken before the objects go: releasing the instance answers what is still pending with its own words
        Vector<CaptureCallback> unanswered;
        for (const IntrusivePtr<WebGpuReadback>& readback : _readbacks) {
            if (CaptureCallback callback = readback->TakeCallback()) {
                unanswered.push_back(std::move(callback));
            }
        }
        _readbacks.clear();
        // What was recorded is never submitted
        _encoder.reset();
        _boundTarget = {};
        _resources.Destroy();
        _canvas.Destroy();
        _backBufferView.reset();
        _backBuffer.reset();
        _queue.reset();
        _device.reset();
        _instance.reset();
        _window = nullptr;
        _width = 0;
        _height = 0;
        _maxTextureSide = 0;
        _blockFormats = {};
        _targetClearColor.reset();
        _loggedBoundAtPresent = false;
        _inFrame = false;

        // Last: a callback may call the renderer
        constexpr StringView kDestroyed = "the renderer was destroyed before the capture was taken";
        for (CaptureCallback& callback : unanswered) {
            callback(std::unexpected(String(kDestroyed)));
        }
        _capture.Answer(std::unexpected(String(kDestroyed)));
    }

    void WebGpuRendererBackend::BeginFrame(const Color& clearColor) {
        Flush();  // quads of the frame before never land in this one
        if (!_device) {
            return;
        }
        if (!_inFrame) {
            if (_window && !FollowWindow()) {
                return;
            }
            _inFrame = true;
            eastl::erase_if(_readbacks, [](const IntrusivePtr<WebGpuReadback>& readback) { return readback->IsAnswered(); });
        }
        _frameClearColor = ColorToLinear(clearColor);
        _frameClear = clearColor;
    }

    bool WebGpuRendererBackend::FollowWindow() {
        int width = 0;
        int height = 0;
        SDL_GetWindowSizeInPixels(_window, &width, &height);
        // No sleep, which would block the page: a hidden tab gets no frames from the browser anyway
        if (width <= 0 || height <= 0) {
            return false;
        }
        const auto pixelWidth = static_cast<uint32_t>(width);
        const auto pixelHeight = static_cast<uint32_t>(height);
        if (pixelWidth == _width && pixelHeight == _height) {
            return true;
        }
        if (!CreateBackBuffer(pixelWidth, pixelHeight)) {
            return false;
        }
        _canvas.Configure(pixelWidth, pixelHeight);
        _canvas.SetSource(_backBufferView.get());
        return true;
    }

    void WebGpuRendererBackend::EndFrame() {
        Flush();
    }

    void WebGpuRendererBackend::Clear(const Color& color) {
        Flush();
        _targetClearColor = ColorToLinear(color);
        _pendingClear = color;
    }

    WGPUCommandEncoder WebGpuRendererBackend::FrameEncoder() {
        if (!_encoder) {
            _encoder.reset(wgpuDeviceCreateCommandEncoder(_device.get(), nullptr));
            _resources.BeginRecording();
        }
        return _encoder.get();
    }

    void WebGpuRendererBackend::Present() {
        BE_PROFILE_SCOPE("WebGpu::Present");
        Flush();
        if (_boundTarget) {
            if (!_loggedBoundAtPresent) {
                _loggedBoundAtPresent = true;
                LOG_ERROR("WebGpuRendererBackend: Present() found a render target still bound (SetRenderTarget() without UnsetRenderTarget()), it is unbound");
            }
            UnsetRenderTarget();
        }
        if (!_inFrame) {
            return;
        }
        _inFrame = false;

        const WGPUCommandEncoder encoder = FrameEncoder();
        ClearColorView(encoder, _backBufferView.get(), _frameClearColor);
        IntrusivePtr<WebGpuReadback> readback;
        bool unwritten = false;
        if (_capture.callback) {
            const auto* target = static_cast<const WebGpuRenderTarget*>(_capture.target.Get());
            unwritten = target && !target->IsWritten();
            if (!unwritten) {
                // What the alpha of a window's picture holds is not on the screen: the canvas is opaque. A target keeps its own
                readback = WebGpuReadback::Record(_device.get(), encoder, target ? target->GetTexture() : _backBuffer.get(), target ? target->GetWidth() : _width,
                                                  target ? target->GetHeight() : _height, !target && _window != nullptr, std::exchange(_capture.callback, {}));
                _capture.target = {};
            }
        }
        if (_canvas.IsCreated()) {
            _canvas.Present(encoder);
        }
        const WebGpuCommandBufferPtr commands(wgpuCommandEncoderFinish(encoder, nullptr));
        const WGPUCommandBuffer submitted = commands.get();
        wgpuQueueSubmit(_queue.get(), 1, &submitted);
        _encoder.reset();
        _resources.EndRecording();
        if (readback) {
            _readbacks.push_back(readback);
            readback->Map();
        }
        // Last: the callback may call the renderer
        if (unwritten) {
            _capture.Answer(std::unexpected(String("nothing has drawn into the render target")));
        }
    }

    void WebGpuRendererBackend::RequestCapture(CaptureCallback callback) {
        if (!_device) {
            if (callback) {
                callback(std::unexpected(String("the WebGPU backend is not started")));
            }
            return;
        }
        _capture.Replace(std::move(callback), {});
    }

    void WebGpuRendererBackend::RequestTargetCapture(IntrusivePtr<IRenderTarget> target, CaptureCallback callback) {
        const auto* webGpuTarget = dynamic_cast<const WebGpuRenderTarget*>(target.Get());
        // IsOwnedBy() also refuses a target of an earlier start, whose GPU texture is gone
        if (!_device || !webGpuTarget || !webGpuTarget->IsOwnedBy(_resources)) {
            if (callback) {
                callback(std::unexpected(String("the capture needs a live render target of this renderer")));
            }
            return;
        }
        if (webGpuTarget->GetColorFormat() != ColorFormat::Output) {
            // The read-back is of four bytes a pixel
            if (callback) {
                callback(std::unexpected(String("the capture reads a target of CreateRenderTarget(), not one of another colour format")));
            }
            return;
        }
        _capture.Replace(std::move(callback), std::move(target));
    }

    uint32_t WebGpuRendererBackend::GetMaxCaptureDelayFrames() const {
        return kCaptureDelayFrames;
    }

    void WebGpuRendererBackend::WaitIdle() {
        if (!_queue || !emscripten_has_asyncify()) {
            return;
        }
        bool done = false;
        WGPUQueueWorkDoneCallbackInfo callback = WGPU_QUEUE_WORK_DONE_CALLBACK_INFO_INIT;
        callback.mode = WGPUCallbackMode_AllowSpontaneous;
        callback.callback = &OnWorkDone;
        callback.userdata1 = &done;
        wgpuQueueOnSubmittedWorkDone(_queue.get(), callback);
        const auto allAnswered = [this]() { return eastl::all_of(_readbacks.begin(), _readbacks.end(), [](const IntrusivePtr<WebGpuReadback>& readback) { return readback->IsAnswered(); }); };
        while (!done || !allAnswered()) {
            emscripten_sleep(kWaitSliceMs);
        }
    }

    std::expected<PixelBuffer, String> WebGpuRendererBackend::DecodeImage(Span<const uint8_t> encoded, uint32_t maxSide) {
        return DecodePngOrJpegImage(encoded, maxSide);
    }

    WebGpuTextureContext WebGpuRendererBackend::TextureContext() {
        return {_device.get(), _queue.get(), _maxTextureSide, _resources};
    }

    IntrusivePtr<ITexture> WebGpuRendererBackend::CreateTexture(const uint8_t* rgba, uint32_t width, uint32_t height, TextureMips mips) {
        if (!_device) {
            return {};
        }
        return WebGpuTexture::Create(*this, TextureContext(), TexturePaths::memory, rgba, width, height, mips, TexelContent::Color);
    }

    IntrusivePtr<ITexture> WebGpuRendererBackend::CreateDataTexture(const uint8_t* rgba, uint32_t width, uint32_t height) {
        if (!_device) {
            return {};
        }
        return WebGpuTexture::Create(*this, TextureContext(), TexturePaths::memory, rgba, width, height, TextureMips::Full(), TexelContent::Data);
    }

    IntrusivePtr<ITexture> WebGpuRendererBackend::CreateHdrTexture(const HdrImage& image) {
        if (!_device) {
            return {};
        }
        return WebGpuTexture::Create(*this, TextureContext(), TexturePaths::memory, image);
    }

    IntrusivePtr<ITexture> WebGpuRendererBackend::CreateFileTexture(PoolString path, const uint8_t* rgba, const MipChain& chain) {
        if (!_device) {
            return {};
        }
        return WebGpuTexture::Create(*this, TextureContext(), path, rgba, chain, TexelContent::Color);
    }

    IntrusivePtr<ITexture> WebGpuRendererBackend::CreateFileTexture(PoolString path, const BlockImage& blocks) {
        // The device would report a format whose feature it does not have, as every start without a device has none
        if (!SamplesBlockFormat(blocks.format)) {
            return {};
        }
        return WebGpuTexture::Create(*this, TextureContext(), path, blocks);
    }

    Optional<TextureBlockFormat> WebGpuRendererBackend::GetSampledBlockFormat() const {
        return PickBlockFormat([this](TextureBlockFormat format) { return SamplesBlockFormat(format); });
    }

    IntrusivePtr<IRenderTarget> WebGpuRendererBackend::CreateRenderTarget(uint32_t width, uint32_t height) {
        if (!_device) {
            return {};
        }
        return WebGpuRenderTarget::Create(_device.get(), _maxTextureSide, _resources, width, height);
    }

    IntrusivePtr<IRenderTarget> WebGpuRendererBackend::CreateColorTarget(uint32_t width, uint32_t height, ColorFormat format) {
        if (!_device) {
            return {};
        }
        return WebGpuRenderTarget::Create(_device.get(), _maxTextureSide, _resources, width, height, format);
    }

    bool WebGpuRendererBackend::CanDrawTexture(const ITexture& texture) const {
        const auto* webGpuTexture = dynamic_cast<const WebGpuTexture*>(&texture);
        return webGpuTexture != nullptr && webGpuTexture->IsOwnedBy(_resources);
    }

    void WebGpuRendererBackend::SetRenderTarget(IRenderTarget* target) {
        BE_PROFILE_SCOPE("WebGpu::SetRenderTarget");
        Flush();
        // The colour of a Clear() is for this binding even when it is dropped: it must not wait for a later one of another target
        const Vec4 clearColor = _targetClearColor.value_or(kOpaqueBlack);
        _targetClearColor.reset();
        _boundClear = _pendingClear;
        _pendingClear = Color{0, 0, 0, 255};
        if (!_inFrame) {
            return;
        }
        auto* webGpuTarget = dynamic_cast<WebGpuRenderTarget*>(target);
        if (webGpuTarget == nullptr || !webGpuTarget->IsOwnedBy(_resources)) {
            LOG_ERROR("WebGpuRendererBackend: SetRenderTarget() got no render target of this backend");
            return;
        }
        if (webGpuTarget->GetColorFormat() != ColorFormat::Output) {
            // The 2D pipelines are made for the back buffer's format, and a pass of another one cannot draw them
            LOG_ERROR("WebGpuRendererBackend: SetRenderTarget() takes a target of CreateRenderTarget(), not one of another colour format; the call does nothing");
            return;
        }
        _boundTarget = IntrusivePtr<WebGpuRenderTarget>(webGpuTarget);
        ClearColorView(FrameEncoder(), webGpuTarget->GetView(), clearColor);
        webGpuTarget->MarkWritten();
    }

    void WebGpuRendererBackend::UnsetRenderTarget() {
        Flush();
        _boundTarget = {};
    }

    void WebGpuRendererBackend::SubmitBatch(const RenderBatch& /*batch*/) {}

}  // namespace BECore
