#include <Common/GpuBloomCases.h>
#include <Common/GpuCases/GpuTestBackend.h>

// The cases need no shader of their own: a page has the shaders of the bloom and the tonemap cooked by the desktop build

namespace BECore::Tests {

    namespace {

        void ForEachBloomBackend(FunctionRef<void(IRenderer&)> body) {
            GpuBackend::ForEach(GpuHdr::kWidth, GpuHdr::kHeight, body);
        }

    }  // namespace

    TEST(BE_GPU_SUITE(BloomPixelTest), TheHaloLiesAroundTheQuadOnly) {
        ForEachBloomBackend([](IRenderer& backend) { GpuBloom::ExpectTheHaloToLieAroundTheQuadOnly(backend); });
    }

    TEST(BE_GPU_SUITE(BloomPixelTest), TheHaloFallsOffAndFollowsTheStrength) {
        ForEachBloomBackend([](IRenderer& backend) { GpuBloom::ExpectTheHaloToFallOffAndToFollowTheStrength(backend); });
    }

    TEST(BE_GPU_SUITE(BloomPixelTest), AThresholdAboveTheSceneLeavesThePictureAsItIs) {
        ForEachBloomBackend([](IRenderer& backend) { GpuBloom::ExpectAThresholdAboveTheSceneToLeaveThePictureAsItIs(backend); });
    }

    TEST(BE_GPU_SUITE(BloomPixelTest), TheLevelCountChangesTheReachNotTheValidity) {
        ForEachBloomBackend([](IRenderer& backend) { GpuBloom::ExpectTheLevelCountToChangeTheReachNotTheValidity(backend); });
    }

}  // namespace BECore::Tests
