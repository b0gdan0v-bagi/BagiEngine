#include <Common/GpuCases/GpuTestBackend.h>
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

}  // namespace BECore::Tests::GpuBackend
