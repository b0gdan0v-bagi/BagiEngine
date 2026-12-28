#include <Common/GpuCases/GpuTestBackend.h>
#include <WebGpu/WebGpuTestSupport.h>

namespace BECore::Tests::GpuBackend {

    void ForEach(uint32_t width, uint32_t height, FunctionRef<void(IRenderer& renderer)> body) {
        WithWebGpuBackend(width, height, [&body](WebGpuRendererBackend& backend) { body(backend); });
    }

    uint32_t FramesInFlight() {
        return kWebGpuFramesInFlight;
    }

    bool DrawsOnSwiftShader() {
        return false;
    }

}  // namespace BECore::Tests::GpuBackend
