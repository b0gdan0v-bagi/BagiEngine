#include <Common/GpuAmbientOcclusionCases.h>
#include <SdlGpu/SdlGpuTestSupport.h>

namespace BECore::Tests {

    namespace {

        void ForEachOcclusionBackend(FunctionRef<void(SdlGpuRendererBackend&)> body) {
            ForEachSdlGpuBackend(GpuAmbientOcclusion::kWidth, GpuAmbientOcclusion::kHeight, [&body](SdlGpuRendererBackend& backend, SdlGpuDriver) { body(backend); });
        }

    }  // namespace

    TEST(SdlGpuAmbientOcclusionPixelTest, AContactDarkensTheFloorAtTheFootOfABox) {
        ForEachOcclusionBackend([](SdlGpuRendererBackend& backend) { GpuAmbientOcclusion::ExpectAContactToDarkenTheFloorAtTheFootOfABox(backend); });
    }

    TEST(SdlGpuAmbientOcclusionPixelTest, AnOpenPlaneKeepsItsBytes) {
        ForEachOcclusionBackend([](SdlGpuRendererBackend& backend) { GpuAmbientOcclusion::ExpectAnOpenPlaneToKeepItsBytes(backend); });
    }

    TEST(SdlGpuAmbientOcclusionPixelTest, ANearObjectLeavesNoHaloBehindIt) {
        ForEachOcclusionBackend([](SdlGpuRendererBackend& backend) { GpuAmbientOcclusion::ExpectNoHaloBehindANearObject(backend); });
    }

    TEST(SdlGpuAmbientOcclusionPixelTest, TheSunStaysUndimmed) {
        ForEachOcclusionBackend([](SdlGpuRendererBackend& backend) { GpuAmbientOcclusion::ExpectTheSunToStayUndimmed(backend); });
    }

    TEST(SdlGpuAmbientOcclusionPixelTest, TheRadiusAndTheStrengthScaleTheOcclusion) {
        ForEachOcclusionBackend([](SdlGpuRendererBackend& backend) { GpuAmbientOcclusion::ExpectTheRadiusAndTheStrengthToScaleTheOcclusion(backend); });
    }

    TEST(SdlGpuAmbientOcclusionPixelTest, TheBlurDoesNotBleedAcrossASilhouette) {
        ForEachOcclusionBackend([](SdlGpuRendererBackend& backend) { GpuAmbientOcclusion::ExpectTheBlurNotToBleedAcrossASilhouette(backend); });
    }

    TEST(SdlGpuAmbientOcclusionPixelTest, ASurfaceUnderAnEnvironmentAndAShadowIsOccluded) {
        ForEachOcclusionBackend([](SdlGpuRendererBackend& backend) { GpuAmbientOcclusion::ExpectASurfaceUnderAnEnvironmentAndAShadowToBeOccluded(backend); });
    }

    TEST(SdlGpuAmbientOcclusionPixelTest, DiscardedPixelsOccludeNothing) {
        ForEachOcclusionBackend([](SdlGpuRendererBackend& backend) { GpuAmbientOcclusion::ExpectDiscardedPixelsToOccludeNothing(backend); });
    }

    TEST(SdlGpuAmbientOcclusionPixelTest, ATranslucentMeshNeitherOccludesNorIsOccluded) {
        ForEachOcclusionBackend([](SdlGpuRendererBackend& backend) { GpuAmbientOcclusion::ExpectATranslucentMeshNeitherToOccludeNorToBeOccluded(backend); });
    }

    TEST(SdlGpuAmbientOcclusionPixelTest, ATargetOfAnotherSizeIsOccluded) {
        ForEachOcclusionBackend([](SdlGpuRendererBackend& backend) { GpuAmbientOcclusion::ExpectATargetOfAnotherSizeToBeOccluded(backend); });
    }

    TEST(SdlGpuAmbientOcclusionPixelTest, AnOcclusionTurnedOffLeavesNoTrace) {
        ForEachOcclusionBackend([](SdlGpuRendererBackend& backend) { GpuAmbientOcclusion::ExpectNoTraceOfAnOcclusionTurnedOff(backend); });
    }

}  // namespace BECore::Tests
