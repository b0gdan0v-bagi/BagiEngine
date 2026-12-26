#include <Common/GpuOriginCases.h>
#include <SdlGpu/SdlGpuTestSupport.h>

namespace BECore::Tests {

    namespace {

        void ForEachOriginBackend(FunctionRef<void(SdlGpuRendererBackend&)> body) {
            ForEachSdlGpuBackend(GpuOrigin::kWidth, GpuOrigin::kHeight, [&body](SdlGpuRendererBackend& backend, SdlGpuDriver) { body(backend); });
        }

    }  // namespace

    TEST(SdlGpuOriginPixelTest, AShiftOfTheOriginBetweenTwoFramesMovesNothingOnScreen) {
        ForEachOriginBackend([](SdlGpuRendererBackend& backend) { GpuOrigin::ExpectAShiftBetweenTwoFramesToMoveNothing(backend); });
    }

    TEST(SdlGpuOriginPixelTest, ASceneTensOfKilometresAwayLooksAsAtTheOrigin) {
        ForEachOriginBackend([](SdlGpuRendererBackend& backend) { GpuOrigin::ExpectASceneFarAwayToLookAsAtTheOrigin(backend); });
    }

}  // namespace BECore::Tests
