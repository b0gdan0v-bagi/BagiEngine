#include <BECore/Renderer/Render3D/Renderer3D.h>
#include <Common/GpuCubeCases.h>
#include <CoreVulkan/VulkanRendererBackend.h>
#include <Vulkan/VulkanTestSupport.h>

namespace BECore::Tests {

    namespace {

        void ForEachCubeBackend(FunctionRef<void(VulkanRendererBackend&)> body) {
            ForEachOffscreenBackend(GpuCube::kWidth, GpuCube::kHeight, body);
        }

    }  // namespace

    TEST(VulkanGpuCubePixelTest, ALitTexturedCubeShowsTheLambertTermOnEveryFaceTheCameraSees) {
        ForEachCubeBackend([](VulkanRendererBackend& backend) { GpuCube::ExpectTheLambertTermOnEveryFaceTheCameraSees(backend); });
    }

    TEST(VulkanGpuCubePixelTest, ATurnedCubeIsLitByItsTurnedNormalsInTheColoursOfTheLights) {
        ForEachCubeBackend([](VulkanRendererBackend& backend) { GpuCube::ExpectATurnedCubeLitInTheColoursOfTheLights(backend); });
    }

    TEST(VulkanGpuCubePixelTest, APassThatClearsTakesItsOwnColour) {
        ForEachCubeBackend([](VulkanRendererBackend& backend) { GpuCube::ExpectAPassThatClearsToTakeItsOwnColour(backend); });
    }

    TEST(VulkanGpuCubePixelTest, AFartherCubeDrawnAfterANearerOneStaysBehindIt) {
        ForEachCubeBackend([](VulkanRendererBackend& backend) { GpuCube::ExpectAFartherCubeDrawnLaterToStayBehind(backend); });
    }

    TEST(VulkanGpuCubePixelTest, A2DRectDrawnAfterThePassCoversTheCube) {
        ForEachCubeBackend([](VulkanRendererBackend& backend) { GpuCube::ExpectA2DRectDrawnAfterThePassToCoverTheCube(backend); });
    }

    TEST(VulkanGpuCubePixelTest, EveryOneOfMoreFramesThanAreInFlightShowsItsOwnConstants) {
        ForEachCubeBackend([](VulkanRendererBackend& backend) { GpuCube::ExpectEveryFrameToShowItsOwnConstants(backend, VulkanRendererBackend::kMaxFramesInFlight); });
    }

    TEST(VulkanGpuCubePixelTest, AnEmptySceneLeavesThePlain2DPicture) {
        ForEachCubeBackend([](VulkanRendererBackend& backend) { GpuCube::ExpectAnEmptySceneToLeaveThePlain2DPicture(backend); });
    }

}  // namespace BECore::Tests
