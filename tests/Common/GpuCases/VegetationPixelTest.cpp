#include <Common/GpuCases/GpuTestBackend.h>
#include <Common/GpuVegetationCases.h>

namespace BECore::Tests {

    TEST(BE_GPU_SUITE(VegetationPixelTest), ACutoutShadowsTheFloorWhereItIsOpaqueAlone) {
        GpuBackend::ForEach(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](IRenderer& backend) { GpuVegetation::ExpectACutoutToCastACutOutShadow(backend); });
    }

    TEST(BE_GPU_SUITE(VegetationPixelTest), ALeafPassesTheSunThroughFromBehind) {
        GpuBackend::ForEach(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](IRenderer& backend) { GpuVegetation::ExpectALeafToPassTheSunThrough(backend); });
    }

    TEST(BE_GPU_SUITE(VegetationPixelTest), TheWindBendsAPostAndItsShadowFromItsRoot) {
        GpuBackend::ForEach(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](IRenderer& backend) { GpuVegetation::ExpectTheWindToBendAPostAndItsShadow(backend); });
    }

    TEST(BE_GPU_SUITE(VegetationPixelTest), TwoCopiesSwayEachByItsOwnPhase) {
        GpuBackend::ForEach(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](IRenderer& backend) { GpuVegetation::ExpectTwoPhasesToLeanUnalike(backend); });
    }

}  // namespace BECore::Tests
