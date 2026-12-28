#include <Common/CookedPicture.h>
#include <Common/GpuCases/GpuTestBackend.h>
#include <Common/GpuSkinningCases.h>
#include <CoreSdlGpu/SdlGpuDevice.h>
#include <CoreSdlGpu/SdlGpuTextureLoader.h>
#include <SdlGpu/SdlGpuTestSupport.h>

namespace BECore::Tests::GpuBackend {

    void ForEach(uint32_t width, uint32_t height, FunctionRef<void(IRenderer& renderer)> body) {
        ForEachSdlGpuBackend(width, height, [&body](SdlGpuRendererBackend& backend, SdlGpuDriver) { body(backend); });
    }

    void ForEachRestartable(uint32_t width, uint32_t height, FunctionRef<void(IRenderer& renderer, FunctionRef<bool()> start)> body) {
        ForEachSdlGpuBackend(width, height, [width, height, &body](SdlGpuRendererBackend& backend, SdlGpuDriver driver) {
            body(backend, [&backend, width, height, driver] { return backend.InitializeOffscreen(width, height, driver).has_value(); });
        });
    }

    IntrusivePtr<IResourceLoader> MakeTextureLoader() {
        return New<SdlGpuTextureLoader>();
    }

    bool SamplesBlockFormat(IRenderer& renderer, TextureBlockFormat format) {
        return static_cast<SdlGpuRendererBackend&>(renderer).SamplesBlockFormat(format);
    }

    Optional<TextureBlockFormat> SampledBlockFormat(IRenderer& renderer) {
        return static_cast<SdlGpuRendererBackend&>(renderer).GetSampledBlockFormat();
    }

    IntrusivePtr<ITexture> CreateFileTexture(IRenderer& renderer, PoolString path, const TextureImage& image) {
        auto& backend = static_cast<SdlGpuRendererBackend&>(renderer);
        if (const BlockImage* blocks = std::get_if<BlockImage>(&image)) {
            return backend.CreateFileTexture(path, *blocks);
        }
        const RgbaLevels& rgba = std::get<RgbaLevels>(image);
        return backend.CreateFileTexture(path, rgba.image.pixels.data(), rgba.chain);
    }

    BlockPictures MakeBlockPictures(const TestTempFolder& folder) {
        return CookBlockPictures(folder);
    }

    uint32_t FramesInFlight() {
        return SdlGpuRendererBackend::kMaxFramesInFlight;
    }

    bool DrawsOnSwiftShader() {
        return false;
    }

    PixelBuffer ReadTarget(IRenderer& renderer, IRenderTarget& target) {
        return ReadSdlGpuTarget(static_cast<SdlGpuRendererBackend&>(renderer), target);
    }

    uint64_t FrameGeometryCapacity(IRenderer& renderer) {
        return static_cast<SdlGpuDevice&>(*renderer.GetGpuDevice()).GetFrameGeometryCapacity();
    }

    bool SaysATargetCallInsideAPassOnce() {
        return true;
    }

    bool StartsTargetsOpaqueBlack() {
        return true;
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
        return "no such shader";
    }

    Path SampleModelFile() {
        return GpuPass::SampleModelSourceFile();
    }

    bool CompilesShaders() {
        return true;
    }

    Optional<CompiledShader> CookedShader(StringView /*name*/) {
        return {};
    }

}  // namespace BECore::Tests::GpuBackend
