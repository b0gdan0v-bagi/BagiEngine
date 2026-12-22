#include <Common/GpuBloomCases.h>
#include <WebGpu/WebGpuTestSupport.h>

// The bloom of the post chain on the WebGPU backend. The cases need no shader of their own: the three bloom shaders and the tonemap come cooked
// from the desktop build, as for GpuHdr's tonemap cases

namespace BECore::Tests {

    namespace {

        void WithBloomBackend(FunctionRef<void(WebGpuRendererBackend& backend)> body) {
            WithWebGpuBackend(GpuHdr::kWidth, GpuHdr::kHeight, body);
        }

    }  // namespace

    TEST(WebGpuBloomPixelTest, TheHaloLiesAroundTheQuadOnly) {
        WithBloomBackend([](WebGpuRendererBackend& backend) { GpuBloom::ExpectTheHaloToLieAroundTheQuadOnly(backend); });
    }

    TEST(WebGpuBloomPixelTest, TheHaloFallsOffAndFollowsTheStrength) {
        WithBloomBackend([](WebGpuRendererBackend& backend) { GpuBloom::ExpectTheHaloToFallOffAndToFollowTheStrength(backend); });
    }

    TEST(WebGpuBloomPixelTest, AThresholdAboveTheSceneLeavesThePictureAsItIs) {
        WithBloomBackend([](WebGpuRendererBackend& backend) { GpuBloom::ExpectAThresholdAboveTheSceneToLeaveThePictureAsItIs(backend); });
    }

    TEST(WebGpuBloomPixelTest, TheLevelCountChangesTheReachNotTheValidity) {
        WithBloomBackend([](WebGpuRendererBackend& backend) { GpuBloom::ExpectTheLevelCountToChangeTheReachNotTheValidity(backend); });
    }

}  // namespace BECore::Tests
