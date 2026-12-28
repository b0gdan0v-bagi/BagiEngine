#include <Common/GpuCases/GpuTestBackend.h>
#include <CoreWebGl/WebGlDevice.h>
#include <WebGl/WebGlTestSupport.h>
#include <emscripten/html5.h>

namespace BECore::Tests::GpuBackend {

    void ForEach(uint32_t width, uint32_t height, FunctionRef<void(IRenderer& renderer)> body) {
        WithWebGlBackend(width, height, [&body](WebGlRendererBackend& backend) { body(backend); });
    }

    void ForEachRestartable(uint32_t width, uint32_t height, FunctionRef<void(IRenderer& renderer, FunctionRef<bool()> start)> body) {
        WithWebGlBackend(width, height, [width, height, &body](WebGlRendererBackend& backend) { body(backend, [&backend, width, height] { return backend.InitializeOffscreen(width, height); }); });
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

    uint64_t FrameGeometryCapacity(IRenderer& renderer) {
        return static_cast<WebGlDevice*>(renderer.GetGpuDevice())->GetFrameGeometryCapacity();
    }

    bool SaysATargetCallInsideAPassOnce() {
        return false;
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
