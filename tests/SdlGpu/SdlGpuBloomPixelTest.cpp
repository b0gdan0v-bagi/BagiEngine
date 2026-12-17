#include <Common/GpuBloomCases.h>
#include <SdlGpu/SdlGpuTestSupport.h>

namespace BECore::Tests {

    namespace {

        void ForEachBloomBackend(FunctionRef<void(SdlGpuRendererBackend&)> body) {
            ForEachSdlGpuBackend(GpuHdr::kWidth, GpuHdr::kHeight, [&body](SdlGpuRendererBackend& backend, SdlGpuDriver) { body(backend); });
        }

    }  // namespace

    TEST(SdlGpuBloomPixelTest, TheHaloLiesAroundTheQuadOnly) {
        ForEachBloomBackend([](SdlGpuRendererBackend& backend) { GpuBloom::ExpectTheHaloToLieAroundTheQuadOnly(backend); });
    }

    TEST(SdlGpuBloomPixelTest, TheHaloFallsOffAndFollowsTheStrength) {
        ForEachBloomBackend([](SdlGpuRendererBackend& backend) { GpuBloom::ExpectTheHaloToFallOffAndToFollowTheStrength(backend); });
    }

    TEST(SdlGpuBloomPixelTest, AThresholdAboveTheSceneLeavesThePictureAsItIs) {
        ForEachBloomBackend([](SdlGpuRendererBackend& backend) { GpuBloom::ExpectAThresholdAboveTheSceneToLeaveThePictureAsItIs(backend); });
    }

    TEST(SdlGpuBloomPixelTest, TheLevelCountChangesTheReachNotTheValidity) {
        ForEachBloomBackend([](SdlGpuRendererBackend& backend) { GpuBloom::ExpectTheLevelCountToChangeTheReachNotTheValidity(backend); });
    }

}  // namespace BECore::Tests
