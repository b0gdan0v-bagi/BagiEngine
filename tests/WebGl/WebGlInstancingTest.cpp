#include <Common/GpuInstancingCases.h>
#include <WebGl/WebGlTestSupport.h>

// Instanced draws on the WebGL backend, which has no base instance: the pictures of the other GPU backends

namespace BECore::Tests {

    namespace {

        void WithPassBackend(FunctionRef<void(WebGlRendererBackend& backend)> body) {
            WithWebGlBackend(GpuPass::kWidth, GpuPass::kHeight, body);
        }

    }  // namespace

    TEST(WebGlInstancingTest, InstancedDrawsCountOneSubmissionAndKeepTheirBlocks) {
        WithPassBackend([](WebGlRendererBackend& backend) {
            GpuPass::ExpectInstancedDrawsToCountOneSubmissionAndKeepTheirBlocks(backend, kWebGlFramesInFlight,
                                                                                [&backend] { return static_cast<WebGlDevice*>(backend.GetGpuDevice())->GetFrameGeometryCapacity(); });
        });
    }

    TEST(WebGlInstancingTest, InstancesHaveTheirOwnPlaceTintAndPartOfTheAtlas) {
        WithPassBackend([](WebGlRendererBackend& backend) { GpuPass::ExpectInstancesToHaveTheirOwnPlaceTintAndPartOfTheAtlas(backend, kWebGlFramesInFlight); });
    }

    TEST(WebGlInstancingTest, AnInstanceBufferDrawsFromAnyFirstInstanceInAnyFrame) {
        WithPassBackend([](WebGlRendererBackend& backend) { GpuPass::ExpectAnInstanceBufferToDrawFromAnyFirstInstanceInAnyFrame(backend, kWebGlFramesInFlight); });
    }

    TEST(WebGlInstancingTest, AnInstancedDepthPassShadowsWhatTheSameBlockDraws) {
        WithPassBackend([](WebGlRendererBackend& backend) { GpuPass::ExpectAnInstancedDepthPassToShadowWhatTheSameBlockDraws(backend, kWebGlFramesInFlight); });
    }

}  // namespace BECore::Tests
