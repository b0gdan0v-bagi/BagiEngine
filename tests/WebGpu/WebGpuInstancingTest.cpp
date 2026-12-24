#include <Common/GpuInstancingCases.h>
#include <WebGpu/WebGpuTestSupport.h>

// Instanced draws on the WebGPU backend: the pictures of the other GPU backends

namespace BECore::Tests {

    namespace {

        void WithPassBackend(FunctionRef<void(WebGpuRendererBackend& backend)> body) {
            WithWebGpuBackend(GpuPass::kWidth, GpuPass::kHeight, body);
        }

    }  // namespace

    TEST(WebGpuInstancingTest, InstancedDrawsCountOneSubmissionAndKeepTheirBlocks) {
        WithPassBackend([](WebGpuRendererBackend& backend) {
            GpuPass::ExpectInstancedDrawsToCountOneSubmissionAndKeepTheirBlocks(backend, kWebGpuFramesInFlight,
                                                                                [&backend] { return static_cast<WebGpuDevice*>(backend.GetGpuDevice())->GetFrameGeometryCapacity(); });
        });
    }

    TEST(WebGpuInstancingTest, InstancesHaveTheirOwnPlaceTintAndPartOfTheAtlas) {
        WithPassBackend([](WebGpuRendererBackend& backend) { GpuPass::ExpectInstancesToHaveTheirOwnPlaceTintAndPartOfTheAtlas(backend, kWebGpuFramesInFlight); });
    }

    TEST(WebGpuInstancingTest, AnInstanceBufferDrawsFromAnyFirstInstanceInAnyFrame) {
        WithPassBackend([](WebGpuRendererBackend& backend) { GpuPass::ExpectAnInstanceBufferToDrawFromAnyFirstInstanceInAnyFrame(backend, kWebGpuFramesInFlight); });
    }

    TEST(WebGpuInstancingTest, AnInstancedDepthPassShadowsWhatTheSameBlockDraws) {
        WithPassBackend([](WebGpuRendererBackend& backend) { GpuPass::ExpectAnInstancedDepthPassToShadowWhatTheSameBlockDraws(backend, kWebGpuFramesInFlight); });
    }

}  // namespace BECore::Tests
