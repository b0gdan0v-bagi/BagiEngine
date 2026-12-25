#include <Common/GpuAmbientOcclusionCases.h>
#include <WebGpu/WebGpuTestSupport.h>

namespace BECore::Tests {

    namespace {

        void ForEachOcclusionBackend(FunctionRef<void(WebGpuRendererBackend& backend)> body) {
            WithWebGpuBackend(GpuAmbientOcclusion::kWidth, GpuAmbientOcclusion::kHeight, body);
        }

    }  // namespace

    TEST(WebGpuAmbientOcclusionPixelTest, AContactDarkensTheFloorAtTheFootOfABox) {
        ForEachOcclusionBackend([](WebGpuRendererBackend& backend) { GpuAmbientOcclusion::ExpectAContactToDarkenTheFloorAtTheFootOfABox(backend); });
    }

    TEST(WebGpuAmbientOcclusionPixelTest, AnOpenPlaneKeepsItsBytes) {
        ForEachOcclusionBackend([](WebGpuRendererBackend& backend) { GpuAmbientOcclusion::ExpectAnOpenPlaneToKeepItsBytes(backend); });
    }

    TEST(WebGpuAmbientOcclusionPixelTest, ANearObjectLeavesNoHaloBehindIt) {
        ForEachOcclusionBackend([](WebGpuRendererBackend& backend) { GpuAmbientOcclusion::ExpectNoHaloBehindANearObject(backend); });
    }

    TEST(WebGpuAmbientOcclusionPixelTest, TheSunStaysUndimmed) {
        ForEachOcclusionBackend([](WebGpuRendererBackend& backend) { GpuAmbientOcclusion::ExpectTheSunToStayUndimmed(backend); });
    }

    TEST(WebGpuAmbientOcclusionPixelTest, TheRadiusAndTheStrengthScaleTheOcclusion) {
        ForEachOcclusionBackend([](WebGpuRendererBackend& backend) { GpuAmbientOcclusion::ExpectTheRadiusAndTheStrengthToScaleTheOcclusion(backend); });
    }

    TEST(WebGpuAmbientOcclusionPixelTest, TheBlurDoesNotBleedAcrossASilhouette) {
        ForEachOcclusionBackend([](WebGpuRendererBackend& backend) { GpuAmbientOcclusion::ExpectTheBlurNotToBleedAcrossASilhouette(backend); });
    }

    TEST(WebGpuAmbientOcclusionPixelTest, ASurfaceUnderAnEnvironmentAndAShadowIsOccluded) {
        ForEachOcclusionBackend([](WebGpuRendererBackend& backend) { GpuAmbientOcclusion::ExpectASurfaceUnderAnEnvironmentAndAShadowToBeOccluded(backend); });
    }

    TEST(WebGpuAmbientOcclusionPixelTest, DiscardedPixelsOccludeNothing) {
        ForEachOcclusionBackend([](WebGpuRendererBackend& backend) { GpuAmbientOcclusion::ExpectDiscardedPixelsToOccludeNothing(backend); });
    }

    TEST(WebGpuAmbientOcclusionPixelTest, ATranslucentMeshNeitherOccludesNorIsOccluded) {
        ForEachOcclusionBackend([](WebGpuRendererBackend& backend) { GpuAmbientOcclusion::ExpectATranslucentMeshNeitherToOccludeNorToBeOccluded(backend); });
    }

    TEST(WebGpuAmbientOcclusionPixelTest, ATargetOfAnotherSizeIsOccluded) {
        ForEachOcclusionBackend([](WebGpuRendererBackend& backend) { GpuAmbientOcclusion::ExpectATargetOfAnotherSizeToBeOccluded(backend); });
    }

    TEST(WebGpuAmbientOcclusionPixelTest, AnOcclusionTurnedOffLeavesNoTrace) {
        ForEachOcclusionBackend([](WebGpuRendererBackend& backend) { GpuAmbientOcclusion::ExpectNoTraceOfAnOcclusionTurnedOff(backend); });
    }

}  // namespace BECore::Tests
