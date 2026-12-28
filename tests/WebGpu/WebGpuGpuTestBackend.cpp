#include <Common/GpuCases/GpuTestBackend.h>
#include <CoreWebGpu/WebGpuDevice.h>
#include <WebGpu/WebGpuTestSupport.h>

namespace BECore::Tests::GpuBackend {

    void ForEach(uint32_t width, uint32_t height, FunctionRef<void(IRenderer& renderer)> body) {
        WithWebGpuBackend(width, height, [&body](WebGpuRendererBackend& backend) { body(backend); });
    }

    void ForEachRestartable(uint32_t width, uint32_t height, FunctionRef<void(IRenderer& renderer, FunctionRef<bool()> start)> body) {
        WithWebGpuBackend(width, height, [width, height, &body](WebGpuRendererBackend& backend) { body(backend, [&backend, width, height] { return backend.InitializeOffscreen(width, height); }); });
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

    uint64_t FrameGeometryCapacity(IRenderer& renderer) {
        return static_cast<WebGpuDevice*>(renderer.GetGpuDevice())->GetFrameGeometryCapacity();
    }

    bool SaysATargetCallInsideAPassOnce() {
        return true;
    }

    bool StartsTargetsOpaqueBlack() {
        return false;
    }

    Path SampleModelFile() {
        // Preloaded by CMakeLists.txt
        return Path("/model/sample_rig.glb");
    }

    bool CompilesShaders() {
        return false;
    }

}  // namespace BECore::Tests::GpuBackend
