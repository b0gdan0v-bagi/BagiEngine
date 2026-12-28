#include <Common/CookedPicture.h>
#include <Common/GpuCases/GpuTestBackend.h>
#include <Common/GpuSkinningCases.h>
#include <CoreVulkan/Gpu/VulkanGpuDevice.h>
#include <CoreVulkan/VulkanTextureLoader.h>
#include <CoreVulkan/VulkanTextureUpload.h>
#include <Vulkan/VulkanTestSupport.h>

namespace BECore::Tests::GpuBackend {

    void ForEach(uint32_t width, uint32_t height, FunctionRef<void(IRenderer& renderer)> body) {
        ForEachOffscreenBackend(width, height, [&body](VulkanRendererBackend& backend) { body(backend); });
    }

    void ForEachRestartable(uint32_t width, uint32_t height, FunctionRef<void(IRenderer& renderer, FunctionRef<bool()> start)> body) {
        ForEachAdapter([width, height, &body](uint32_t adapter) {
            const IntrusivePtr<VulkanRendererBackend> backend = New<VulkanRendererBackend>();
            const auto start = [&backend, width, height, adapter] { return backend->InitializeOffscreen(width, height, adapter).has_value(); };
            if (start()) {
                body(*backend, start);
            } else {
                ADD_FAILURE() << "the backend did not start";
            }
            backend->Destroy();
        });
    }

    IntrusivePtr<IResourceLoader> MakeTextureLoader() {
        return New<VulkanTextureLoader>();
    }

    bool SamplesBlockFormat(IRenderer& renderer, TextureBlockFormat format) {
        return static_cast<VulkanRendererBackend&>(renderer).SamplesBlockFormat(format);
    }

    Optional<TextureBlockFormat> SampledBlockFormat(IRenderer& renderer) {
        return static_cast<VulkanRendererBackend&>(renderer).GetSampledBlockFormat();
    }

    IntrusivePtr<ITexture> CreateFileTexture(IRenderer& renderer, PoolString path, const TextureImage& image) {
        auto& backend = static_cast<VulkanRendererBackend&>(renderer);
        if (const BlockImage* blocks = std::get_if<BlockImage>(&image)) {
            return VulkanTextureUpload::Upload(backend, path, *blocks);
        }
        const RgbaLevels& rgba = std::get<RgbaLevels>(image);
        return VulkanTextureUpload::Upload(backend, path, rgba.image.pixels.data(), rgba.chain, TexelContent::Color);
    }

    BlockPictures MakeBlockPictures(const TestTempFolder& folder) {
        return CookBlockPictures(folder);
    }

    uint32_t FramesInFlight() {
        return static_cast<uint32_t>(VulkanRendererBackend::kMaxFramesInFlight);
    }

    bool DrawsOnSwiftShader() {
        return false;
    }

    PixelBuffer ReadTarget(IRenderer& renderer, IRenderTarget& target) {
        return Tests::ReadTarget(static_cast<VulkanRendererBackend&>(renderer), target);
    }

    uint64_t FrameGeometryCapacity(IRenderer& renderer) {
        return static_cast<VulkanGpuDevice&>(*renderer.GetGpuDevice()).GetFrameGeometryCapacity();
    }

    bool SaysATargetCallInsideAPassOnce() {
        return true;
    }

    bool StartsTargetsOpaqueBlack() {
        return true;
    }

    bool ShowsOffscreenTargetsToImGui() {
        return false;
    }

    bool RefusesImpossibleSizes() {
        return false;
    }

    bool SurvivesWhatOutlivesDestroy() {
        return false;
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
