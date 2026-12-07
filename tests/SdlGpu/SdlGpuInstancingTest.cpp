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

}  // namespace BECore::Tests
