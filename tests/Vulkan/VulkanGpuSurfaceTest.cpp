#include <Common/GpuSurfaceCases.h>
#include <CoreVulkan/VulkanRendererBackend.h>
#include <Vulkan/VulkanTestSupport.h>

namespace BECore::Tests {

    TEST(VulkanGpuSurfaceTest, ANormalMapLeansTheSurfaceAlongItsUvs) {
        ForEachOffscreenBackend(GpuPass::kWidth, GpuPass::kHeight, [](VulkanRendererBackend& backend) { GpuPass::ExpectANormalMapToLeanTheSurfaceAlongItsUvs(backend); });
    }

    TEST(VulkanGpuSurfaceTest, ACutoutDropsWhatLiesUnderTheCutoff) {
        ForEachOffscreenBackend(GpuPass::kWidth, GpuPass::kHeight, [](VulkanRendererBackend& backend) { GpuPass::ExpectACutoutToDropWhatLiesUnderTheCutoff(backend); });
    }

    TEST(VulkanGpuSurfaceTest, ABackFaceIsLitFromItsOwnSide) {
        ForEachOffscreenBackend(GpuPass::kWidth, GpuPass::kHeight, [](VulkanRendererBackend& backend) { GpuPass::ExpectABackFaceToBeLitFromItsOwnSide(backend); });
    }

    TEST(VulkanGpuSurfaceTest, RendererThreeDDrawsPlainAndSurfaceMaterialsInOneShadowedPass) {
        ForEachOffscreenBackend(GpuPass::kWidth, GpuPass::kHeight, [](VulkanRendererBackend& backend) { GpuPass::ExpectRendererThreeDToDrawPlainAndSurfaceMaterialsInOneShadowedPass(backend); });
    }

}  // namespace BECore::Tests
