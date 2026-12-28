#include <Common/GpuCases/GpuTestBackend.h>
#include <SdlGpu/SdlGpuTestSupport.h>

namespace BECore::Tests::GpuBackend {

    void ForEach(uint32_t width, uint32_t height, FunctionRef<void(IRenderer& renderer)> body) {
        ForEachSdlGpuBackend(width, height, [&body](SdlGpuRendererBackend& backend, SdlGpuDriver) { body(backend); });
    }

    uint32_t FramesInFlight() {
        return SdlGpuRendererBackend::kMaxFramesInFlight;
    }

    bool DrawsOnSwiftShader() {
        return false;
    }

}  // namespace BECore::Tests::GpuBackend
