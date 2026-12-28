#include <BECore/Renderer/MipChain.h>
#include <Common/GpuPageCases/GpuPageTestBackend.h>
#include <CoreSDL/SDLMainWindow.h>
#include <CoreWebGpu/WebGpuDevice.h>
#include <CoreWebGpu/WebGpuTexture.h>
#include <CoreWebGpu/WebGpuTextureLoader.h>
#include <SDL3/SDL_video.h>
#include <WebGpu/WebGpuTestSupport.h>

namespace BECore::Tests::GpuBackend {

    void ForEach(uint32_t width, uint32_t height, FunctionRef<void(IRenderer& renderer)> body) {
        WithWebGpuBackend(width, height, [&body](WebGpuRendererBackend& backend) { body(backend); });
    }

    void ForEachRestartable(uint32_t width, uint32_t height, FunctionRef<void(IRenderer& renderer, FunctionRef<bool()> start)> body) {
        WithWebGpuBackend(width, height, [width, height, &body](WebGpuRendererBackend& backend) { body(backend, [&backend, width, height] { return backend.InitializeOffscreen(width, height); }); });
    }

    void WithWindowBackend(uint32_t width, uint32_t height, FunctionRef<void(IRenderer& renderer)> body) {
        EngineEnvironment::EnsureCoreServices();
        const int errorsBefore = GetWebGpuPageErrorCount();
        SDLMainWindow window;
        ASSERT_TRUE(window.Initialize("config/SDLWindowConfig.xml"));
        const IntrusivePtr<WebGpuRendererBackend> backend = New<WebGpuRendererBackend>();
        ASSERT_TRUE(backend->Initialize(window));
        ASSERT_TRUE(SDL_SetWindowSize(window.GetSDLWindow(), static_cast<int>(width), static_cast<int>(height)));
        body(*backend);
        ExpectNoWebGpuErrorSince(*backend, errorsBefore);
        backend->Destroy();
        window.Destroy();
    }

    IntrusivePtr<IResourceLoader> MakeTextureLoader() {
        return New<WebGpuTextureLoader>();
    }

    bool SamplesBlockFormat(IRenderer& renderer, TextureBlockFormat format) {
        return static_cast<WebGpuRendererBackend&>(renderer).SamplesBlockFormat(format);
    }

    Optional<TextureBlockFormat> SampledBlockFormat(IRenderer& renderer) {
        return static_cast<WebGpuRendererBackend&>(renderer).GetSampledBlockFormat();
    }

    IntrusivePtr<ITexture> CreateFileTexture(IRenderer& renderer, PoolString path, const TextureImage& image) {
        auto& backend = static_cast<WebGpuRendererBackend&>(renderer);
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
        return kWebGpuFramesInFlight;
    }

    bool DrawsOnSwiftShader() {
        return false;
    }

    PixelBuffer ReadTarget(IRenderer& renderer, IRenderTarget& target) {
        return ReadWebGpuTarget(static_cast<WebGpuRendererBackend&>(renderer), target);
    }

    PixelBuffer ReadTextureLevel(IRenderer& renderer, const ITexture& texture, uint32_t level) {
        const uint32_t width = MipChain::LevelSide(static_cast<uint32_t>(texture.GetWidth()), level);
        const uint32_t height = MipChain::LevelSide(static_cast<uint32_t>(texture.GetHeight()), level);
        return ReadWebGpuPixels(static_cast<WebGpuRendererBackend&>(renderer), static_cast<const WebGpuTexture&>(texture).GetTexture(), level, width, height);
    }

    uint64_t FrameGeometryCapacity(IRenderer& renderer) {
        return static_cast<WebGpuDevice*>(renderer.GetGpuDevice())->GetFrameGeometryCapacity();
    }

    bool SaysATargetCallInsideAPassOnce() {
        return true;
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
        return "no Wgsl program";
    }

    Path SampleModelFile() {
        // Preloaded by CMakeLists.txt
        return Path("/model/sample_rig.glb");
    }

    bool CompilesShaders() {
        return false;
    }

}  // namespace BECore::Tests::GpuBackend
