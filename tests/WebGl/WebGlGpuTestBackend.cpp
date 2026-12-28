#include <BECore/Renderer/MipChain.h>
#include <Common/GpuPageCases/GpuPageTestBackend.h>
#include <CoreSDL/SDLMainWindow.h>
#include <CoreWebGl/WebGlDevice.h>
#include <CoreWebGl/WebGlTexture.h>
#include <CoreWebGl/WebGlTextureLoader.h>
#include <SDL3/SDL_video.h>
#include <WebGl/WebGlTestSupport.h>
#include <emscripten/html5.h>

namespace BECore::Tests::GpuBackend {

    void ForEach(uint32_t width, uint32_t height, FunctionRef<void(IRenderer& renderer)> body) {
        WithWebGlBackend(width, height, [&body](WebGlRendererBackend& backend) { body(backend); });
    }

    void ForEachRestartable(uint32_t width, uint32_t height, FunctionRef<void(IRenderer& renderer, FunctionRef<bool()> start)> body) {
        WithWebGlBackend(width, height, [width, height, &body](WebGlRendererBackend& backend) { body(backend, [&backend, width, height] { return backend.InitializeOffscreen(width, height); }); });
    }

    void WithWindowBackend(uint32_t width, uint32_t height, FunctionRef<void(IRenderer& renderer)> body) {
        EngineEnvironment::EnsureCoreServices();
        SDLMainWindow window;
        ASSERT_TRUE(window.Initialize("config/SDLWindowConfig.xml"));
        const IntrusivePtr<WebGlRendererBackend> backend = New<WebGlRendererBackend>();
        ASSERT_TRUE(backend->Initialize(window));
        ASSERT_TRUE(SDL_SetWindowSize(window.GetSDLWindow(), static_cast<int>(width), static_cast<int>(height)));
        body(*backend);
        ExpectNoGlError();
        backend->Destroy();
        window.Destroy();
    }

    IntrusivePtr<IResourceLoader> MakeTextureLoader() {
        return New<WebGlTextureLoader>();
    }

    bool SamplesBlockFormat(IRenderer& renderer, TextureBlockFormat format) {
        return static_cast<WebGlRendererBackend&>(renderer).SamplesBlockFormat(format);
    }

    Optional<TextureBlockFormat> SampledBlockFormat(IRenderer& renderer) {
        return static_cast<WebGlRendererBackend&>(renderer).GetSampledBlockFormat();
    }

    IntrusivePtr<ITexture> CreateFileTexture(IRenderer& renderer, PoolString path, const TextureImage& image) {
        auto& backend = static_cast<WebGlRendererBackend&>(renderer);
        if (const BlockImage* blocks = std::get_if<BlockImage>(&image)) {
            return backend.CreateFileTexture(path, *blocks);
        }
        const RgbaLevels& rgba = std::get<RgbaLevels>(image);
        return backend.CreateFileTexture(path, rgba.image.pixels.data(), rgba.chain);
    }

    BlockPictures MakeBlockPictures(const TestTempFolder& /*folder*/) {
        // Where CMakeLists.txt preloads CookedSample/; the flat one has levels smaller than a block
        return {"/cooked_sample/picture.png", "/cooked_sample/flat.png"};
    }

    uint32_t FramesInFlight() {
        return kWebGlFramesInFlight;
    }

    bool DrawsOnSwiftShader() {
        // GL_RENDERER is masked without the extension
        emscripten_webgl_enable_extension(emscripten_webgl_get_current_context(), "WEBGL_debug_renderer_info");
        constexpr GLenum kUnmaskedRenderer = 0x9246;
        const auto* name = reinterpret_cast<const char*>(glGetString(kUnmaskedRenderer));
        return name && StringView(name).find("SwiftShader") != StringView::npos;
    }

    PixelBuffer ReadTarget(IRenderer& /*renderer*/, IRenderTarget& target) {
        return ReadWebGlTarget(target);
    }

    PixelBuffer ReadTextureLevel(IRenderer& /*renderer*/, const ITexture& texture, uint32_t level) {
        const auto name = static_cast<const WebGlTexture&>(texture).GetGlTexture();
        const uint32_t width = MipChain::LevelSide(static_cast<uint32_t>(texture.GetWidth()), level);
        const uint32_t height = MipChain::LevelSide(static_cast<uint32_t>(texture.GetHeight()), level);
        GLuint framebuffer = 0;
        glGenFramebuffers(1, &framebuffer);
        glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, name, static_cast<GLint>(level));
        PixelBuffer image = ReadBoundFramebuffer(width, height);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glDeleteFramebuffers(1, &framebuffer);
        return image;
    }

    uint64_t FrameGeometryCapacity(IRenderer& renderer) {
        return static_cast<WebGlDevice*>(renderer.GetGpuDevice())->GetFrameGeometryCapacity();
    }

    bool SaysATargetCallInsideAPassOnce() {
        return false;
    }

    bool StartsTargetsOpaqueBlack() {
        return false;
    }

    bool ShowsOffscreenTargetsToImGui() {
        return true;
    }

    bool RefusesImpossibleSizes() {
        return true;
    }

    bool SurvivesWhatOutlivesDestroy() {
        return true;
    }

    StringView UnknownShaderReason() {
        return "no GlslEs program";
    }

    Path SampleModelFile() {
        // Preloaded by CMakeLists.txt
        return Path("/model/sample_rig.glb");
    }

    bool CompilesShaders() {
        return false;
    }

}  // namespace BECore::Tests::GpuBackend
