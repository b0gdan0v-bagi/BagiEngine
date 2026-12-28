#include <Common/GpuAmbientOcclusionCases.h>
#include <Common/GpuCases/GpuTestBackend.h>

namespace BECore::Tests {

    namespace {

        void ForEachOcclusionBackend(FunctionRef<void(IRenderer&)> body) {
            GpuBackend::ForEach(GpuAmbientOcclusion::kWidth, GpuAmbientOcclusion::kHeight, body);
        }

    }  // namespace

    TEST(BE_GPU_SUITE(AmbientOcclusionPixelTest), AContactDarkensTheFloorAtTheFootOfABox) {
        ForEachOcclusionBackend([](IRenderer& backend) { GpuAmbientOcclusion::ExpectAContactToDarkenTheFloorAtTheFootOfABox(backend); });
    }

    TEST(BE_GPU_SUITE(AmbientOcclusionPixelTest), AnOpenPlaneKeepsItsBytes) {
        ForEachOcclusionBackend([](IRenderer& backend) { GpuAmbientOcclusion::ExpectAnOpenPlaneToKeepItsBytes(backend); });
    }

    TEST(BE_GPU_SUITE(AmbientOcclusionPixelTest), ANearObjectLeavesNoHaloBehindIt) {
        ForEachOcclusionBackend([](IRenderer& backend) { GpuAmbientOcclusion::ExpectNoHaloBehindANearObject(backend); });
    }

    TEST(BE_GPU_SUITE(AmbientOcclusionPixelTest), TheSunStaysUndimmed) {
        ForEachOcclusionBackend([](IRenderer& backend) { GpuAmbientOcclusion::ExpectTheSunToStayUndimmed(backend); });
    }

    TEST(BE_GPU_SUITE(AmbientOcclusionPixelTest), TheRadiusAndTheStrengthScaleTheOcclusion) {
        ForEachOcclusionBackend([](IRenderer& backend) { GpuAmbientOcclusion::ExpectTheRadiusAndTheStrengthToScaleTheOcclusion(backend); });
    }

    TEST(BE_GPU_SUITE(AmbientOcclusionPixelTest), TheBlurDoesNotBleedAcrossASilhouette) {
        ForEachOcclusionBackend([](IRenderer& backend) { GpuAmbientOcclusion::ExpectTheBlurNotToBleedAcrossASilhouette(backend); });
    }

    TEST(BE_GPU_SUITE(AmbientOcclusionPixelTest), ASurfaceUnderAnEnvironmentAndAShadowIsOccluded) {
        ForEachOcclusionBackend([](IRenderer& backend) { GpuAmbientOcclusion::ExpectASurfaceUnderAnEnvironmentAndAShadowToBeOccluded(backend); });
    }

    TEST(BE_GPU_SUITE(AmbientOcclusionPixelTest), DiscardedPixelsOccludeNothing) {
        ForEachOcclusionBackend([](IRenderer& backend) { GpuAmbientOcclusion::ExpectDiscardedPixelsToOccludeNothing(backend); });
    }

    TEST(BE_GPU_SUITE(AmbientOcclusionPixelTest), ATranslucentMeshNeitherOccludesNorIsOccluded) {
        ForEachOcclusionBackend([](IRenderer& backend) { GpuAmbientOcclusion::ExpectATranslucentMeshNeitherToOccludeNorToBeOccluded(backend); });
    }

    TEST(BE_GPU_SUITE(AmbientOcclusionPixelTest), ATargetOfAnotherSizeIsOccluded) {
        ForEachOcclusionBackend([](IRenderer& backend) { GpuAmbientOcclusion::ExpectATargetOfAnotherSizeToBeOccluded(backend); });
    }

    TEST(BE_GPU_SUITE(AmbientOcclusionPixelTest), AnOcclusionTurnedOffLeavesNoTrace) {
        ForEachOcclusionBackend([](IRenderer& backend) { GpuAmbientOcclusion::ExpectNoTraceOfAnOcclusionTurnedOff(backend); });
    }

}  // namespace BECore::Tests
