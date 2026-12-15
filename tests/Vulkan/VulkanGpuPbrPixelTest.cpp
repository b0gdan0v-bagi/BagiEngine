#include <Common/GpuPbrCases.h>
#include <CoreVulkan/VulkanRendererBackend.h>
#include <Vulkan/VulkanTestSupport.h>

namespace BECore::Tests {

    namespace {

        void ForEachPbrBackend(FunctionRef<void(VulkanRendererBackend&)> body) {
            ForEachOffscreenBackend(GpuPbr::kWidth, GpuPbr::kHeight, body);
        }

    }  // namespace

    TEST(VulkanGpuPbrPixelTest, AnEmissiveMaterialAddsItsColor) {
        ForEachPbrBackend([](VulkanRendererBackend& backend) { GpuPbr::ExpectAnEmissiveMaterialToAddItsColor(backend); });
    }

    TEST(VulkanGpuPbrPixelTest, MetallicTakesTheDiffuseDownToTheAmbientTerm) {
        ForEachPbrBackend([](VulkanRendererBackend& backend) { GpuPbr::ExpectMetallicToTakeTheDiffuseDownToTheAmbientTerm(backend); });
    }

    TEST(VulkanGpuPbrPixelTest, EachInstanceOfADrawTakesItsOwnFactors) {
        ForEachPbrBackend([](VulkanRendererBackend& backend) { GpuPbr::ExpectEachInstanceOfADrawToTakeItsOwnFactors(backend); });
    }

    TEST(VulkanGpuPbrPixelTest, TheFactorsReachPlainSurfaceAndSkinnedInstances) {
        ForEachPbrBackend([](VulkanRendererBackend& backend) { GpuPbr::ExpectTheFactorsToReachPlainSurfaceAndSkinnedInstances(backend); });
    }

}  // namespace BECore::Tests
