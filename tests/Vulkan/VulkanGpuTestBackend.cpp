#include <Common/GpuCases/GpuTestBackend.h>
#include <Common/GpuSkinningCases.h>
#include <CoreVulkan/Gpu/VulkanGpuDevice.h>
#include <Vulkan/VulkanTestSupport.h>

namespace BECore::Tests::GpuBackend {

    void ForEach(uint32_t width, uint32_t height, FunctionRef<void(IRenderer& renderer)> body) {
        ForEachOffscreenBackend(width, height, [&body](VulkanRendererBackend& backend) { body(backend); });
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
