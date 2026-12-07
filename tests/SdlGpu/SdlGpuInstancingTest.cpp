#include <Common/GpuInstancingCases.h>
#include <CoreSdlGpu/SdlGpuDevice.h>
#include <SdlGpu/SdlGpuTestSupport.h>

namespace BECore::Tests {

    TEST(SdlGpuInstancingTest, InstancedDrawsCountOneSubmissionAndKeepTheirBlocks) {
        ForEachSdlGpuBackend(GpuPass::kWidth, GpuPass::kHeight, [](SdlGpuRendererBackend& backend, SdlGpuDriver) {
            GpuPass::ExpectInstancedDrawsToCountOneSubmissionAndKeepTheirBlocks(backend, SdlGpuRendererBackend::kMaxFramesInFlight,
                                                                                [&backend] { return static_cast<SdlGpuDevice&>(*backend.GetGpuDevice()).GetFrameGeometryCapacity(); });
        });
    }

    TEST(SdlGpuInstancingTest, InstancesHaveTheirOwnPlaceTintAndPartOfTheAtlas) {
        ForEachSdlGpuBackend(GpuPass::kWidth, GpuPass::kHeight, [](SdlGpuRendererBackend& backend, SdlGpuDriver) {
            GpuPass::ExpectInstancesToHaveTheirOwnPlaceTintAndPartOfTheAtlas(backend, SdlGpuRendererBackend::kMaxFramesInFlight);
        });
    }

    TEST(SdlGpuInstancingTest, AnInstancedDepthPassShadowsWhatTheSameBlockDraws) {
        ForEachSdlGpuBackend(GpuPass::kWidth, GpuPass::kHeight, [](SdlGpuRendererBackend& backend, SdlGpuDriver) {
            GpuPass::ExpectAnInstancedDepthPassToShadowWhatTheSameBlockDraws(backend, SdlGpuRendererBackend::kMaxFramesInFlight);
        });
    }

}  // namespace BECore::Tests
