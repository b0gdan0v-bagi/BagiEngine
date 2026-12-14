#include <Common/GpuLightCases.h>
#include <CoreVulkan/VulkanRendererBackend.h>
#include <Vulkan/VulkanTestSupport.h>

namespace BECore::Tests {

    namespace {

        void ForEachLightBackend(FunctionRef<void(VulkanRendererBackend&)> body) {
            ForEachOffscreenBackend(GpuLight::kWidth, GpuLight::kHeight, body);
        }

    }  // namespace

    TEST(VulkanGpuLightPixelTest, APointLightFadesWithTheDistanceAndEndsAtItsRange) {
        ForEachLightBackend([](VulkanRendererBackend& backend) { GpuLight::ExpectAPointLightToFadeWithTheDistanceAndEndAtItsRange(backend); });
    }

    TEST(VulkanGpuLightPixelTest, ASpotLightsItsConeAlone) {
        ForEachLightBackend([](VulkanRendererBackend& backend) { GpuLight::ExpectASpotToLightItsConeAlone(backend); });
    }

    TEST(VulkanGpuLightPixelTest, EachInstanceOfADrawTakesItsOwnLamps) {
        ForEachLightBackend([](VulkanRendererBackend& backend) { GpuLight::ExpectEachInstanceOfADrawToTakeItsOwnLamps(backend); });
    }

    TEST(VulkanGpuLightPixelTest, SurfaceAndSkinnedMeshesTakeALocalLight) {
        ForEachLightBackend([](VulkanRendererBackend& backend) { GpuLight::ExpectSurfaceAndSkinnedMeshesToTakeALocalLight(backend); });
    }

    TEST(VulkanGpuLightPixelTest, ALocalLightAddsInsideTheSunsShadow) {
        ForEachLightBackend([](VulkanRendererBackend& backend) { GpuLight::ExpectALocalLightToAddInsideTheSunsShadow(backend); });
    }

}  // namespace BECore::Tests
