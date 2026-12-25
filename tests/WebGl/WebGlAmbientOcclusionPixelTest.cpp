#include <Common/GpuAmbientOcclusionCases.h>
#include <WebGl/WebGlTestSupport.h>

namespace BECore::Tests {

    namespace {

        void ForEachOcclusionBackend(FunctionRef<void(WebGlRendererBackend& backend)> body) {
            WithWebGlBackend(GpuAmbientOcclusion::kWidth, GpuAmbientOcclusion::kHeight, body);
        }

    }  // namespace

    TEST(WebGlAmbientOcclusionPixelTest, AContactDarkensTheFloorAtTheFootOfABox) {
        ForEachOcclusionBackend([](WebGlRendererBackend& backend) { GpuAmbientOcclusion::ExpectAContactToDarkenTheFloorAtTheFootOfABox(backend); });
    }

    TEST(WebGlAmbientOcclusionPixelTest, AnOpenPlaneKeepsItsBytes) {
        ForEachOcclusionBackend([](WebGlRendererBackend& backend) { GpuAmbientOcclusion::ExpectAnOpenPlaneToKeepItsBytes(backend); });
    }

    TEST(WebGlAmbientOcclusionPixelTest, ANearObjectLeavesNoHaloBehindIt) {
        ForEachOcclusionBackend([](WebGlRendererBackend& backend) { GpuAmbientOcclusion::ExpectNoHaloBehindANearObject(backend); });
    }

    TEST(WebGlAmbientOcclusionPixelTest, TheSunStaysUndimmed) {
        ForEachOcclusionBackend([](WebGlRendererBackend& backend) { GpuAmbientOcclusion::ExpectTheSunToStayUndimmed(backend); });
    }

    TEST(WebGlAmbientOcclusionPixelTest, TheRadiusAndTheStrengthScaleTheOcclusion) {
        ForEachOcclusionBackend([](WebGlRendererBackend& backend) { GpuAmbientOcclusion::ExpectTheRadiusAndTheStrengthToScaleTheOcclusion(backend); });
    }

    TEST(WebGlAmbientOcclusionPixelTest, TheBlurDoesNotBleedAcrossASilhouette) {
        ForEachOcclusionBackend([](WebGlRendererBackend& backend) { GpuAmbientOcclusion::ExpectTheBlurNotToBleedAcrossASilhouette(backend); });
    }

    TEST(WebGlAmbientOcclusionPixelTest, ASurfaceUnderAnEnvironmentAndAShadowIsOccluded) {
        ForEachOcclusionBackend([](WebGlRendererBackend& backend) { GpuAmbientOcclusion::ExpectASurfaceUnderAnEnvironmentAndAShadowToBeOccluded(backend); });
    }

    TEST(WebGlAmbientOcclusionPixelTest, DiscardedPixelsOccludeNothing) {
        ForEachOcclusionBackend([](WebGlRendererBackend& backend) { GpuAmbientOcclusion::ExpectDiscardedPixelsToOccludeNothing(backend); });
    }

    TEST(WebGlAmbientOcclusionPixelTest, ATranslucentMeshNeitherOccludesNorIsOccluded) {
        ForEachOcclusionBackend([](WebGlRendererBackend& backend) { GpuAmbientOcclusion::ExpectATranslucentMeshNeitherToOccludeNorToBeOccluded(backend); });
    }

    TEST(WebGlAmbientOcclusionPixelTest, ATargetOfAnotherSizeIsOccluded) {
        ForEachOcclusionBackend([](WebGlRendererBackend& backend) { GpuAmbientOcclusion::ExpectATargetOfAnotherSizeToBeOccluded(backend); });
    }

    TEST(WebGlAmbientOcclusionPixelTest, AnOcclusionTurnedOffLeavesNoTrace) {
        ForEachOcclusionBackend([](WebGlRendererBackend& backend) { GpuAmbientOcclusion::ExpectNoTraceOfAnOcclusionTurnedOff(backend); });
    }

}  // namespace BECore::Tests
