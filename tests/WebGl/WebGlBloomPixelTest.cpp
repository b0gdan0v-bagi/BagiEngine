#include <Common/GpuBloomCases.h>
#include <WebGl/WebGlTestSupport.h>

// The bloom of the post chain on the WebGL backend. The cases need no shader of their own: the three bloom shaders and the tonemap come cooked
// from the desktop build, as for GpuHdr's tonemap cases

namespace BECore::Tests {

    namespace {

        void WithBloomBackend(FunctionRef<void(WebGlRendererBackend& backend)> body) {
            WithWebGlBackend(GpuHdr::kWidth, GpuHdr::kHeight, body);
        }

    }  // namespace

    TEST(WebGlBloomPixelTest, TheHaloLiesAroundTheQuadOnly) {
        WithBloomBackend([](WebGlRendererBackend& backend) { GpuBloom::ExpectTheHaloToLieAroundTheQuadOnly(backend); });
    }

    TEST(WebGlBloomPixelTest, TheHaloFallsOffAndFollowsTheStrength) {
        WithBloomBackend([](WebGlRendererBackend& backend) { GpuBloom::ExpectTheHaloToFallOffAndToFollowTheStrength(backend); });
    }

    TEST(WebGlBloomPixelTest, AThresholdAboveTheSceneLeavesThePictureAsItIs) {
        WithBloomBackend([](WebGlRendererBackend& backend) { GpuBloom::ExpectAThresholdAboveTheSceneToLeaveThePictureAsItIs(backend); });
    }

    TEST(WebGlBloomPixelTest, TheLevelCountChangesTheReachNotTheValidity) {
        WithBloomBackend([](WebGlRendererBackend& backend) { GpuBloom::ExpectTheLevelCountToChangeTheReachNotTheValidity(backend); });
    }

}  // namespace BECore::Tests
