#include "WebGlRendererBackend.h"

#include <BECore/Application/CommandLine.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/MainWindow/IMainWindow.h>
#include <BECore/Profiler/FrameStats/FrameStatsCollector.h>
#include <BECore/Renderer/Gpu/GpuValidation.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Text/FontAtlasLibrary.h>
#include <BECore/UI/UIBoxTextureCache.h>
#include <CoreSDL/ImageFile.h>
#include <CoreSDL/ImageLoadJob.h>
#include <CoreSDL/SDLMainWindow.h>
#include <CoreSDL/ScopedHint.h>
#include <CoreWebGl/WebGlProgram.h>
#include <CoreWebGl/WebGlStorage.h>
#include <CoreWebGl/WebGlTexture.h>
#include <Events/ApplicationEvents.h>
#include <Events/RenderEvents.h>
#include <GLES3/gl3.h>
#include <Generated/WebGlRendererBackend.gen.hpp>
#include <SDL3/SDL_events.h>
#include <SDL3/SDL_init.h>
#include <SDL3/SDL_video.h>
#ifdef __EMSCRIPTEN__
#include <emscripten/html5_webgl.h>
#endif

namespace BECore {

    namespace {

        constexpr int kEsMajorVersion = 3;
        constexpr int kEsMinorVersion = 0;
        // Emscripten's loop leaves requestAnimationFrame for a timer on an interval of 0
        constexpr int kVsyncInterval = 1;
        constexpr int kNoVsyncInterval = 0;
        constexpr const char* kOffscreenWindowTitle = "BagiEngine offscreen";
        constexpr uint8_t kOpaqueAlpha = 255;
        constexpr GLsizei kPresentVertexCount = 3;
        // The check of a lost context: after this many presented frames the backend loses its context as Android does
        constexpr StringView kLoseContextFlag = "--webgl-lose-context";
        // The colour of a target bound without a Clear() before it, linear
        const Vec4 kOpaqueBlack{0.0f, 0.0f, 0.0f, 1.0f};

        // One triangle that covers the canvas. The canvas, like an Android window, has its row 0 at the bottom, the back buffer at the top of the picture
        constexpr StringView kPresentVertexSource = R"glsl(#version 300 es
out vec2 uv;
void main() {
    vec2 position = vec2(float((gl_VertexID & 1) << 2) - 1.0, float((gl_VertexID & 2) << 1) - 1.0);
    uv = vec2(0.5 + position.x * 0.5, 0.5 - position.y * 0.5);
    gl_Position = vec4(position, 0.0, 1.0);
}
)glsl";

        // The sampler decodes the sRGB texel and the canvas stores what it is given (WebGL has no sRGB default framebuffer, and the Android
        // window SDL makes is not an sRGB surface): encode again
        constexpr StringView kPresentFragmentSource = R"glsl(#version 300 es
precision highp float;
uniform highp sampler2D image;
in vec2 uv;
out vec4 color;
void main() {
    vec3 value = texture(image, uv).rgb;
    vec3 low = value * 12.92;
    vec3 high = 1.055 * pow(value, vec3(1.0 / 2.4)) - 0.055;
    color = vec4(mix(high, low, vec3(lessThanEqual(value, vec3(0.0031308)))), 1.0);
}
)glsl";

        // A canvas gives a later context the state the one before it left, so nothing is assumed to be as GL starts it
        void ResetState() {
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
            glBindVertexArray(0);
            glUseProgram(0);
            glBindBuffer(GL_ARRAY_BUFFER, 0);
            glBindBuffer(GL_UNIFORM_BUFFER, 0);
            glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
            glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
            // Rows of pixels go in and out packed, one after another
            glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
            glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
            glPixelStorei(GL_UNPACK_SKIP_ROWS, 0);
            glPixelStorei(GL_UNPACK_SKIP_PIXELS, 0);
            glPixelStorei(GL_PACK_ALIGNMENT, 4);
            glPixelStorei(GL_PACK_ROW_LENGTH, 0);
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, 0);
            glDisable(GL_BLEND);
            glDisable(GL_CULL_FACE);
            glDisable(GL_DEPTH_TEST);
            glDisable(GL_SCISSOR_TEST);
            glDisable(GL_STENCIL_TEST);
            glDisable(GL_DITHER);
            glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
            glDepthMask(GL_TRUE);
            // The shaders turn Y over (row 0 of a framebuffer is the top of the picture), which turns the winding on the target round too
            glFrontFace(GL_CW);
        }

    }  // namespace

    bool WebGlRendererBackend::Initialize(IMainWindow& window) {
        BE_PROFILE_SCOPE("WebGl::Initialize");
        if (_context) {
            LOG_ERROR("WebGlRendererBackend: already started");
            return false;
        }
        auto* sdlWindow = dynamic_cast<SDLMainWindow*>(&window);
        if (!sdlWindow || sdlWindow->IsHeadless() || !sdlWindow->GetSDLWindow()) {
            LOG_ERROR("WebGlRendererBackend: it needs an SDL window that is not headless");
            return false;
        }
        SDL_Window* nativeWindow = sdlWindow->GetSDLWindow();
        int width = 0;
        int height = 0;
        SDL_GetWindowSizeInPixels(nativeWindow, &width, &height);
        if (!StartVideo() || !CreateContext(*nativeWindow) || !CreateFrameResources(static_cast<uint32_t>(std::max(width, 1)), static_cast<uint32_t>(std::max(height, 1)))) {
            Destroy();
            return false;
        }
        _window = nativeWindow;
        SetSwapInterval();
        if (const Optional<StringView> frames = CoreManager::GetCommandLine().FindValue(kLoseContextFlag)) {
            _loseContextAtFrame = StringUtils::ParseNumber<uint64_t>(*frames).value_or(0);
            if (_loseContextAtFrame == 0) {
                LOG_ERROR("WebGlRendererBackend: {} takes a number of frames above 0, not '{}'", kLoseContextFlag, *frames);
            }
        }

        Subscribe<RenderEvents::RenderPresentEvent, &WebGlRendererBackend::Present>(this);
        Subscribe<ApplicationEvents::ApplicationCleanUpEvent, &WebGlRendererBackend::Destroy>(this);
        Subscribe<RenderEvents::ImGuiInitEvent, &WebGlRendererBackend::OnImGuiInit>(this);
        Subscribe<RenderEvents::ImGuiShutdownEvent, &WebGlRendererBackend::ShutdownImGui>(this);
        Subscribe<RenderEvents::ImGuiNewFrameEvent, &WebGlRendererBackend::OnImGuiNewFrame>(this);
        Subscribe<RenderEvents::ImGuiRenderEvent, &WebGlRendererBackend::OnImGuiRender>(this);
        Subscribe<SDLEvents::RenderDeviceResetEvent, &WebGlRendererBackend::OnRenderDeviceReset>(this);

        LOG_INFO("WebGlRendererBackend: Initialized, {} x {}", _width, _height);
        return true;
    }

    void WebGlRendererBackend::SetSwapInterval() {
        if (!SDL_GL_SetSwapInterval(_uncapped ? kNoVsyncInterval : kVsyncInterval)) {
            LOG_WARNING("WebGlRendererBackend: cannot set the swap interval: {}", SDL_GetError());
        }
    }

    bool WebGlRendererBackend::InitializeOffscreen(uint32_t width, uint32_t height) {
        BE_PROFILE_SCOPE("WebGl::InitializeOffscreen");
        if (_context) {
            LOG_ERROR("WebGlRendererBackend: already started");
            return false;
        }
        if (width == 0 || height == 0) {
            LOG_ERROR("WebGlRendererBackend: a back buffer of {} x {} has no pixels", width, height);
            return false;
        }
        if (!StartVideo()) {
            return false;
        }
        _offscreenWindow = SDL_CreateWindow(kOffscreenWindowTitle, static_cast<int>(width), static_cast<int>(height), SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN);
        if (!_offscreenWindow) {
            LOG_ERROR("WebGlRendererBackend: cannot make a window for the context: {}", SDL_GetError());
            Destroy();
            return false;
        }
        if (!CreateContext(*_offscreenWindow) || !CreateFrameResources(width, height)) {
            Destroy();
            return false;
        }
        LOG_INFO("WebGlRendererBackend: Initialized offscreen, {} x {}", width, height);
        return true;
    }

    bool WebGlRendererBackend::StartVideo() {
        // Read only when this call starts the subsystem: an offscreen run shows nothing, so the display may sleep
        const ScopedHint screenSaver(SDL_HINT_VIDEO_ALLOW_SCREENSAVER, kHintEnabled);
        if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) {
            LOG_ERROR("WebGlRendererBackend: cannot start the video system: {}", SDL_GetError());
            return false;
        }
        _holdsVideo = true;
        return true;
    }

    bool WebGlRendererBackend::CreateContext(SDL_Window& window) {
        SDL_GL_ResetAttributes();
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, kEsMajorVersion);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, kEsMinorVersion);
        // An opaque canvas without buffers of its own: everything is drawn into framebuffers of the backend
        SDL_GL_SetAttribute(SDL_GL_ALPHA_SIZE, 0);
        SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 0);
        SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 0);
        _context = SDL_GL_CreateContext(&window);
        if (!_context) {
            LOG_ERROR("WebGlRendererBackend: no OpenGL ES 3.0 (WebGL 2) context: {}", SDL_GetError());
            return false;
        }
#ifdef PLATFORM_ANDROID
        // The context took the EGL config of the window's surface, which SDL chose by the attributes of the window's creation. After a pause
        // SDL makes the surface again with the config the attributes choose then; one that differs from the context's leaves every GL call
        // without effect (no texture name, a black screen) while EGL reports no error. So the attributes go back to those of the window
        SDL_GL_ResetAttributes();
#endif
        ResetState();
        SetBatchingEnabled(true);
        GLint maxTextureSide = 0;
        glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxTextureSide);
        _maxTextureSide = static_cast<uint32_t>(std::max(maxTextureSide, 0));
        for (const TextureBlockFormat format : EnumUtils<TextureBlockFormat>::Values()) {
            _blockFormats[static_cast<size_t>(format)] = EnableWebGlBlockFormat(format);
        }
        _floatTargets = EnableWebGlFloatTargets();
        _maxAnisotropy = EnableWebGlAnisotropy();
        _frameTimer.Create();
        return true;
    }

    bool WebGlRendererBackend::CreateFrameResources(uint32_t width, uint32_t height) {
        if (!CreateBackBuffer(width, height) || !CreatePresentPass()) {
            return false;
        }
        CreateGpuDevice();
        return true;
    }

    void WebGlRendererBackend::CreateGpuDevice() {
        _gpuDevice = New<WebGlDevice>();
        _gpuDevice->Initialize(*this, _objects, _maxTextureSide, _maxAnisotropy);
    }

    bool WebGlRendererBackend::CreateBackBuffer(uint32_t width, uint32_t height) {
        const GLuint texture = width <= _maxTextureSide && height <= _maxTextureSide ? CreateWebGlTexture(GL_SRGB8_ALPHA8, width, height, 1) : 0;
        const GLuint framebuffer = texture != 0 ? CreateWebGlFramebuffer(texture) : 0;
        glBindTexture(GL_TEXTURE_2D, 0);
        if (framebuffer == 0) {
            LOG_ERROR("WebGlRendererBackend: cannot make a back buffer of {} x {}", width, height);
            glDeleteTextures(1, &texture);
            return false;
        }
        ReleaseBackBuffer();
        _backBufferTexture = texture;
        _backBufferFramebuffer = framebuffer;
        _width = width;
        _height = height;
        return true;
    }

    void WebGlRendererBackend::ReleaseBackBuffer() {
        // GL ignores the name 0
        glDeleteFramebuffers(1, &_backBufferFramebuffer);
        glDeleteTextures(1, &_backBufferTexture);
        _backBufferFramebuffer = 0;
        _backBufferTexture = 0;
    }

    bool WebGlRendererBackend::CreatePresentPass() {
        // The sampler stays on texture unit 0, where a uniform starts
        const std::expected<uint32_t, String> program = LinkWebGlProgram({kPresentVertexSource, kPresentFragmentSource});
        if (!program) {
            LOG_ERROR("WebGlRendererBackend: the present pass: {}", program.error());
            return false;
        }
        _presentProgram = *program;
        glGenVertexArrays(1, &_presentVertexArray);
        return true;
    }

    void WebGlRendererBackend::Destroy() {
        // The open batch is not submitted; dropping it releases its texture while the context is there
        DiscardBatch();
        // Before the context, when nothing else has: its textures and program are of it
        ShutdownImGui();
        // Before the device and the context, which its pipelines and its texture are of
        _painter.Reset();
        EndDrawPass();
        if (_gpuDevice) {
            _gpuDevice->Destroy();
            _gpuDevice = {};
        }
        _boundTarget = {};
        _capture.target = {};
        if (_context) {
            _frameTimer.Destroy();
            _objects.Destroy();
            glDeleteProgram(_presentProgram);
            glDeleteVertexArrays(1, &_presentVertexArray);
            _presentProgram = 0;
            _presentVertexArray = 0;
            ReleaseBackBuffer();
            SDL_GL_DestroyContext(_context);
            _context = nullptr;
        }
        _window = nullptr;
        if (_offscreenWindow) {
            SDL_DestroyWindow(_offscreenWindow);
            _offscreenWindow = nullptr;
        }
        if (_holdsVideo) {
            SDL_QuitSubSystem(SDL_INIT_VIDEO);
            _holdsVideo = false;
        }
        _width = 0;
        _height = 0;
        _inFrame = false;
        _targetClearColor.reset();
        _maxTextureSide = 0;
        _floatTargets = false;
        _backBufferWritten = false;
        _loggedBoundAtPresent = false;
        _loggedDrawInGpuPass = false;
        _contextLost = false;
        _loseContextAtFrame = 0;
        _presentedFrames = 0;

        // Last: the callback may call the renderer
        _capture.Answer(std::unexpected(String("the renderer was destroyed before the capture was taken")));
    }

    void WebGlRendererBackend::BeginFrame(const Color& clearColor) {
        Flush();  // quads of the frame before never land in this one
        if (!_context || _contextLost) {
            return;
        }
        if (!_inFrame) {
            if (_window && !FollowWindow()) {
                return;
            }
            _inFrame = true;
            _backBufferWritten = false;
            EndDrawPass();
            _gpuDevice->BeginFrame();
            if (const Optional<double> gpuMs = _frameTimer.Take()) {
                CoreManager::GetFrameStats().SetGpuTime(*gpuMs);
            }
            _frameTimer.Begin();
        }
        _frameClearColor = ColorToLinear(clearColor);
        _frameClear = clearColor;
    }

    bool WebGlRendererBackend::FollowWindow() {
        int width = 0;
        int height = 0;
        SDL_GetWindowSizeInPixels(_window, &width, &height);
        // No sleep, which would block the page: a hidden tab gets no frames from the browser anyway
        if (width <= 0 || height <= 0) {
            return false;
        }
        const auto pixelWidth = static_cast<uint32_t>(width);
        const auto pixelHeight = static_cast<uint32_t>(height);
        return (pixelWidth == _width && pixelHeight == _height) || CreateBackBuffer(pixelWidth, pixelHeight);
    }

    void WebGlRendererBackend::EndFrame() {
        Flush();
    }

    void WebGlRendererBackend::Clear(const Color& color) {
        Flush();
        _targetClearColor = ColorToLinear(color);
        _pendingClear = color;
    }

    Color WebGlRendererBackend::GetOutputClearColor() const {
        return _boundTarget ? _boundClear : _frameClear;
    }

    void WebGlRendererBackend::Present() {
        BE_PROFILE_SCOPE("WebGl::Present");
        Flush();
        if (_gpuDevice) {
            _gpuDevice->ClosePassAtPresent();
        }
        if (_boundTarget) {
            if (!_loggedBoundAtPresent) {
                _loggedBoundAtPresent = true;
                LOG_ERROR("WebGlRendererBackend: Present() found a render target still bound (SetRenderTarget() without UnsetRenderTarget()), it is unbound");
            }
            UnsetRenderTarget();
        }
        if (!_inFrame) {
            return;
        }
        _inFrame = false;
        EndDrawPass();
        if (!_backBufferWritten) {
            ClearWebGlColor(_backBufferFramebuffer, _frameClearColor);
        }
        Optional<CaptureResult> captured;
        if (_capture.callback) {
            captured = ReadCapture();
        }
        if (_window) {
            DrawToCanvas();
        }
        _frameTimer.End();
        if (_window) {
            SDL_GL_SwapWindow(_window);
            if (_loseContextAtFrame != 0 && ++_presentedFrames == _loseContextAtFrame) {
                LoseContextForCheck();
            }
        }
        // Last: the callback may call the renderer
        if (captured) {
            _capture.Answer(std::move(*captured));
        }
    }

    void WebGlRendererBackend::DrawToCanvas() {
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glViewport(0, 0, static_cast<GLsizei>(_width), static_cast<GLsizei>(_height));
        glDisable(GL_BLEND);
        glDisable(GL_CULL_FACE);
        glDisable(GL_DEPTH_TEST);
        glDisable(GL_SCISSOR_TEST);
        glUseProgram(_presentProgram);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, _backBufferTexture);
        glBindVertexArray(_presentVertexArray);
        glDrawArrays(GL_TRIANGLES, 0, kPresentVertexCount);
        glBindVertexArray(0);
        glBindTexture(GL_TEXTURE_2D, 0);
    }

    void WebGlRendererBackend::LoseContextForCheck() {
        // As SDL on Android when the context did not live through a pause (SDL_androidevents.c): it is gone, a context of SDL's default
        // attributes is current, and the reset waits in the queue
        LOG_WARNING("WebGlRendererBackend: {} takes the GL context away", kLoseContextFlag);
        SDL_GL_MakeCurrent(_window, nullptr);
        SDL_GL_DestroyContext(_context);
        _context = nullptr;
        if (!SDL_GL_CreateContext(_window)) {
            LOG_ERROR("WebGlRendererBackend: {}: no context in its place: {}", kLoseContextFlag, SDL_GetError());
        }
        SDL_Event event;
        SDL_zero(event);
        event.type = SDL_EVENT_RENDER_DEVICE_RESET;
        event.render.windowID = SDL_GetWindowID(_window);
        SDL_PushEvent(&event);
    }

    void WebGlRendererBackend::OnRenderDeviceReset(const SDLEvents::RenderDeviceResetEvent& event) {
        // A reset of the targets alone is Direct3D's; a GL context SDL made again is the whole device
        if (event.targetsOnly || !_window) {
            return;
        }
        BE_PROFILE_SCOPE("WebGl::DeviceReset");
        const bool wasInFrame = _inFrame;
        // A listener may let go of a texture the batch still names
        DiscardBatch();
        EndDrawPass();
        _boundTarget = {};
        _inFrame = false;

        // SDL made a context of its default attributes current. With no context current, every delete below reaches none: a name of the
        // old context may be a live object of the new one
        SDL_GLContext made = SDL_GL_GetCurrentContext();
        SDL_GL_MakeCurrent(_window, nullptr);
        if (made != nullptr && made != _context) {
            SDL_GL_DestroyContext(made);
        }

        // Phase 1: every holder drops what it made of this renderer before anything is made in the new context
        RenderEvents::DeviceResetEvent::Emit(false);
        CoreManager::GetFontAtlasLibrary().Clear();
        CoreManager::GetUIBoxTextureCache().Clear();
        const bool imgui = _imgui.IsStarted();
        _imgui.Stop();  // ImGui makes its textures again at its next frame
        _painter.Reset();
        if (_gpuDevice) {
            _gpuDevice->Destroy();
            _gpuDevice = {};
        }
        _objects.Lose();
        _backBufferTexture = 0;
        _backBufferFramebuffer = 0;
        _presentProgram = 0;
        _presentVertexArray = 0;
        if (_context) {
            SDL_GL_DestroyContext(_context);
            _context = nullptr;
        }

        if (!CreateContext(*_window) || !CreateFrameResources(_width, _height)) {
            _objects.DisownEmpty();
            _contextLost = true;
            LOG_ERROR("WebGlRendererBackend: the system took the GL context and no new one can be set up, so nothing is drawn any more");
            return;
        }
        _contextLost = false;  // a reset that failed before this one left it set
        SetSwapInterval();
        const RemadeCounts remade = RemakeResources();
        _objects.DisownEmpty();
        if (imgui && !_imgui.Start(_maxTextureSide)) {
            LOG_ERROR("WebGlRendererBackend: ImGui is not drawn after the GL context was made again");
        }
        // A texture made from pixels has no source to read again: the atlases and box textures are made again at their next draw, anything
        // else is its owner's (RenderEvents::DeviceRestoredEvent)
        LOG_WARNING("WebGlRendererBackend: the system took the GL context; made {} file textures and {} render targets again ({} failed)", remade.textures, remade.targets, remade.failed);
        // The reset came between BeginFrame() and Present(): the frame goes on in the new context
        if (wasInFrame && FollowWindow()) {
            _inFrame = true;
            _backBufferWritten = false;
            _gpuDevice->BeginFrame();
        }
        RenderEvents::DeviceRestoredEvent::Emit(false);
    }

    WebGlRendererBackend::RemadeCounts WebGlRendererBackend::RemakeResources() {
        RemadeCounts counts;
        Vector<WebGlTexture*> files;
        CoreManager::GetResourceManager().GetCache().ForEach([this, &files](PoolString /*path*/, IResource& resource) {
            auto* texture = dynamic_cast<WebGlTexture*>(&resource);
            if (texture != nullptr && texture->IsOwnedBy(_objects)) {
                files.push_back(texture);
            }
        });
        const Optional<TextureBlockFormat> blockFormat = GetSampledBlockFormat();
        for (WebGlTexture* texture : files) {
            const PoolString path = texture->GetPath();
            const std::expected<TextureImage, String> image = ReadTextureImage(path, MakeTextureLoadOptions(path, blockFormat));
            if (!image) {
                LOG_ERROR("WebGlRendererBackend: after the GL context was lost, {}", image.error());
                ++counts.failed;  // it draws nothing from now on (CanDrawTexture)
                continue;
            }
            bool made = false;
            if (const BlockImage* blocks = std::get_if<BlockImage>(&*image)) {
                made = texture->Remake(*this, _maxTextureSide, *blocks);
            } else {
                const RgbaLevels& rgba = std::get<RgbaLevels>(*image);
                made = texture->Remake(*this, _maxTextureSide, rgba.image.pixels.data(), rgba.chain);
            }
            if (made) {
                ++counts.textures;
            } else {
                ++counts.failed;
            }
        }
        for (WebGlRenderTarget* target : _objects.GetTargets()) {
            if (target->Remake()) {
                ++counts.targets;
            } else {
                ++counts.failed;
            }
        }
        return counts;
    }

    void WebGlRendererBackend::RequestCapture(CaptureCallback callback) {
        if (!_context) {
            if (callback) {
                callback(std::unexpected(String("the WebGL backend is not started")));
            }
            return;
        }
        _capture.Replace(std::move(callback), {});
    }

    void WebGlRendererBackend::RequestTargetCapture(IntrusivePtr<IRenderTarget> target, CaptureCallback callback) {
        const auto* webGlTarget = dynamic_cast<const WebGlRenderTarget*>(target.Get());
        // IsOwnedBy() also refuses a target of an earlier start, whose GL objects are gone
        if (!_context || !webGlTarget || !webGlTarget->IsOwnedBy(_objects)) {
            if (callback) {
                callback(std::unexpected(String("the capture needs a live render target of this renderer")));
            }
            return;
        }
        if (webGlTarget->GetColorFormat() != ColorFormat::Output) {
            // The read-back is of four bytes a pixel
            if (callback) {
                callback(std::unexpected(String("the capture reads a target of CreateRenderTarget(), not one of another colour format")));
            }
            return;
        }
        _capture.Replace(std::move(callback), std::move(target));
    }

    CaptureResult WebGlRendererBackend::ReadCapture() const {
        BE_PROFILE_SCOPE("WebGl::ReadCapture");
        if (_contextLost) {
            return std::unexpected(String("the GL context is lost"));
        }
#ifdef __EMSCRIPTEN__
        if (emscripten_is_webgl_context_lost(emscripten_webgl_get_current_context())) {
            return std::unexpected(String("the WebGL context is lost"));
        }
#endif
        const auto* target = static_cast<const WebGlRenderTarget*>(_capture.target.Get());
        // A context made anew after the request has emptied the target, or has refused it and left it without GL objects
        if (target && (!target->IsOwnedBy(_objects) || !target->IsWritten())) {
            return std::unexpected(String("nothing has drawn into the render target"));
        }
        PixelBuffer image;
        image.width = target ? target->GetWidth() : _width;
        image.height = target ? target->GetHeight() : _height;
        image.rgba.resize(static_cast<size_t>(image.width) * image.height * kBytesPerPixel);
        glBindFramebuffer(GL_FRAMEBUFFER, target ? target->GetGlFramebuffer() : _backBufferFramebuffer);
        // The stored sRGB bytes, the top row of the picture first
        glReadPixels(0, 0, static_cast<GLsizei>(image.width), static_cast<GLsizei>(image.height), GL_RGBA, GL_UNSIGNED_BYTE, image.rgba.data());
        // What the alpha of a window's picture holds is not on the screen: the canvas is opaque. A target keeps its own
        if (!target && _window) {
            for (size_t alpha = kBytesPerPixel - 1; alpha < image.rgba.size(); alpha += kBytesPerPixel) {
                image.rgba[alpha] = kOpaqueAlpha;
            }
        }
        return image;
    }

    std::expected<PixelBuffer, String> WebGlRendererBackend::DecodeImage(Span<const uint8_t> encoded, uint32_t maxSide) {
        return DecodePngOrJpegImage(encoded, maxSide);
    }

    ImageDecodeFunction WebGlRendererBackend::GetPoolImageDecoder() const {
        return &DecodePngOrJpegImage;
    }

    IntrusivePtr<ITexture> WebGlRendererBackend::CreateTexture(const uint8_t* rgba, uint32_t width, uint32_t height, TextureMips mips) {
        if (!_context) {
            return {};
        }
        return WebGlTexture::Create(*this, _objects, _maxTextureSide, TexturePaths::memory, rgba, width, height, mips, TexelContent::Color);
    }

    IntrusivePtr<ITexture> WebGlRendererBackend::CreateFileTexture(PoolString path, const uint8_t* rgba, const MipChain& chain) {
        if (!_context) {
            return {};
        }
        return WebGlTexture::Create(*this, _objects, _maxTextureSide, path, rgba, chain, TexelContent::Color);
    }

    IntrusivePtr<ITexture> WebGlRendererBackend::CreateFileTexture(PoolString path, const BlockImage& blocks) {
        // GL would raise an error for a format whose extension is not on
        if (!SamplesBlockFormat(blocks.format)) {
            return {};
        }
        return WebGlTexture::Create(*this, _objects, _maxTextureSide, path, blocks);
    }

    Optional<TextureBlockFormat> WebGlRendererBackend::GetSampledBlockFormat() const {
        return PickBlockFormat([this](TextureBlockFormat format) { return SamplesBlockFormat(format); });
    }

    IntrusivePtr<ITexture> WebGlRendererBackend::CreateDataTexture(const uint8_t* rgba, uint32_t width, uint32_t height) {
        if (!_context) {
            return {};
        }
        return WebGlTexture::Create(*this, _objects, _maxTextureSide, TexturePaths::memory, rgba, width, height, TextureMips::Full(), TexelContent::Data);
    }

    IntrusivePtr<ITexture> WebGlRendererBackend::CreateHdrTexture(const HdrImage& image) {
        if (!_context) {
            return {};
        }
        return WebGlTexture::Create(*this, _objects, _maxTextureSide, TexturePaths::memory, image);
    }

    IntrusivePtr<IRenderTarget> WebGlRendererBackend::CreateRenderTarget(uint32_t width, uint32_t height) {
        if (!_context) {
            return {};
        }
        return WebGlRenderTarget::Create(_objects, _maxTextureSide, width, height);
    }

    IntrusivePtr<IRenderTarget> WebGlRendererBackend::CreateColorTarget(uint32_t width, uint32_t height, ColorFormat format) {
        if (!_context || (format != ColorFormat::Output && !_floatTargets)) {
            return {};
        }
        return WebGlRenderTarget::Create(_objects, _maxTextureSide, width, height, format);
    }

    bool WebGlRendererBackend::CanDrawTexture(const ITexture& texture) const {
        const auto* webGlTexture = dynamic_cast<const WebGlTexture*>(&texture);
        return webGlTexture != nullptr && webGlTexture->IsOwnedBy(_objects);
    }

    void WebGlRendererBackend::SetRenderTarget(IRenderTarget* target) {
        BE_PROFILE_SCOPE("WebGl::SetRenderTarget");
        Flush();
        // The colour of a Clear() is for this binding even when it is dropped: it must not wait for a later one of another target
        const Vec4 clearColor = _targetClearColor.value_or(kOpaqueBlack);
        _targetClearColor.reset();
        _boundClear = _pendingClear;
        _pendingClear = Color{0, 0, 0, 255};
        if (!_inFrame) {
            return;
        }
        if (_gpuDevice->IsPassOpen()) {
            LOG_ERROR("WebGlRendererBackend: SetRenderTarget() inside a pass of the GPU device does nothing (end the pass first)");
            return;
        }
        auto* webGlTarget = dynamic_cast<WebGlRenderTarget*>(target);
        if (webGlTarget == nullptr || !webGlTarget->IsOwnedBy(_objects)) {
            LOG_ERROR("WebGlRendererBackend: SetRenderTarget() got no render target of this backend");
            return;
        }
        if (webGlTarget->GetColorFormat() != ColorFormat::Output) {
            // The 2D pipelines are made for the back buffer's format, and a pass of another one cannot draw them
            LOG_ERROR("WebGlRendererBackend: SetRenderTarget() takes a target of CreateRenderTarget(), not one of another colour format; the call does nothing");
            return;
        }
        EndDrawPass();
        _boundTarget = IntrusivePtr<WebGlRenderTarget>(webGlTarget);
        ClearWebGlColor(webGlTarget->GetGlFramebuffer(), clearColor);
        webGlTarget->MarkWritten();
    }

    void WebGlRendererBackend::UnsetRenderTarget() {
        Flush();
        if (_boundTarget && _gpuDevice && _gpuDevice->IsPassOpen()) {
            LOG_ERROR("WebGlRendererBackend: UnsetRenderTarget() inside a pass of the GPU device (end the pass first); the target is unbound");
        }
        EndDrawPass();
        _boundTarget = {};
    }

    String WebGlRendererBackend::GetNoGpuDeviceReason() const {
        return String("the WebGL backend is not started");
    }

    std::expected<WebGlColorTarget, StringView> WebGlRendererBackend::FindColorTarget(const PassDesc& desc) const {
        WebGlRenderTarget* renderTarget = _boundTarget.Get();
        if (desc.target) {
            renderTarget = dynamic_cast<WebGlRenderTarget*>(desc.target);
            if (renderTarget == nullptr || !renderTarget->IsOwnedBy(_objects)) {
                return std::unexpected(StringView("the target of the pass is not a render target of this backend"));
            }
        }
        WebGlColorTarget target;
        target.renderTarget = renderTarget;
        target.framebuffer = renderTarget ? renderTarget->GetGlFramebuffer() : _backBufferFramebuffer;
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

    bool WebGlRendererBackend::EnsureDrawPass() {
        if (!_inFrame) {
            return false;
        }
        if (_gpuDevice->IsPassOpen()) {
            if (!_loggedDrawInGpuPass) {
                _loggedDrawInGpuPass = true;
                LOG_ERROR("WebGlRendererBackend: a 2D draw inside a pass of the GPU device is dropped (end the pass first)");
            }
            return false;
        }
        if (_drawTarget) {
            return true;
        }
        PassDesc desc;
        desc.colorLoadOp = PassLoadOp::Load;
        const std::expected<WebGlColorTarget, StringView> target = FindColorTarget(desc);
        ASSERT(target.has_value(), "a pass that names no target has one");
        if (target->loadOp == PassLoadOp::Clear) {
            ClearWebGlColor(target->framebuffer, target->clearColor);
        }
        MarkWritten(target->renderTarget);
        _drawTarget = *target;
        _painterNeedsNewPass = true;
        return true;
    }

    bool WebGlRendererBackend::PrepareDraw() {
        if (!EnsureDrawPass()) {
            return false;
        }
        const Optional<Rect> clip = GetClipRect();
        return !clip || ScissorInTarget(*clip, _drawTarget->width, _drawTarget->height).has_value();
    }

    void WebGlRendererBackend::SubmitBatch(const RenderBatch& batch) {
        // A batch gathered when nothing can be drawn is dropped like the draws made then
        if (!EnsureDrawPass()) {
            return;
        }
        const bool newPass = std::exchange(_painterNeedsNewPass, false);
        _gpuDevice->RecordInto2DPass({}, *_drawTarget, newPass, [this, &batch, newPass] {
            if (newPass) {
                _painter.NewPass(_drawTarget->width, _drawTarget->height, true);  // every colour target here is sRGB
            }
            _painter.Draw(*this, *_gpuDevice, batch, GetClipRect());
        });
    }

}  // namespace BECore
