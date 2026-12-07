#include <BECore/Renderer/Render3D/Renderer3D.h>
#include <Common/GpuCubeCases.h>
#include <SdlGpu/SdlGpuTestSupport.h>

namespace BECore::Tests {

    namespace {

        void ForEachCubeBackend(FunctionRef<void(SdlGpuRendererBackend&)> body) {
            ForEachSdlGpuBackend(GpuCube::kWidth, GpuCube::kHeight, [&body](SdlGpuRendererBackend& backend, SdlGpuDriver) { body(backend); });
        }

    }  // namespace

    TEST(SdlGpuCubePixelTest, ALitTexturedCubeShowsTheLambertTermOnEveryFaceTheCameraSees) {
        ForEachCubeBackend([](SdlGpuRendererBackend& backend) { GpuCube::ExpectTheLambertTermOnEveryFaceTheCameraSees(backend); });
    }

    TEST(SdlGpuCubePixelTest, ATurnedCubeIsLitByItsTurnedNormalsInTheColoursOfTheLights) {
        ForEachCubeBackend([](SdlGpuRendererBackend& backend) { GpuCube::ExpectATurnedCubeLitInTheColoursOfTheLights(backend); });
    }

    TEST(SdlGpuCubePixelTest, APassThatClearsTakesItsOwnColour) {
        ForEachCubeBackend([](SdlGpuRendererBackend& backend) { GpuCube::ExpectAPassThatClearsToTakeItsOwnColour(backend); });
    }

    TEST(SdlGpuCubePixelTest, AFartherCubeDrawnAfterANearerOneStaysBehindIt) {
        ForEachCubeBackend([](SdlGpuRendererBackend& backend) { GpuCube::ExpectAFartherCubeDrawnLaterToStayBehind(backend); });
    }

    TEST(SdlGpuCubePixelTest, A2DRectDrawnAfterThePassCoversTheCube) {
        ForEachCubeBackend([](SdlGpuRendererBackend& backend) { GpuCube::ExpectA2DRectDrawnAfterThePassToCoverTheCube(backend); });
    }

    TEST(SdlGpuCubePixelTest, EveryOneOfMoreFramesThanAreInFlightShowsItsOwnConstants) {
        ForEachCubeBackend([](SdlGpuRendererBackend& backend) { GpuCube::ExpectEveryFrameToShowItsOwnConstants(backend, SdlGpuRendererBackend::kMaxFramesInFlight); });
    }

    TEST(SdlGpuCubePixelTest, AnEmptySceneLeavesThePlain2DPicture) {
        ForEachCubeBackend([](SdlGpuRendererBackend& backend) { GpuCube::ExpectAnEmptySceneToLeaveThePlain2DPicture(backend); });
    }

}  // namespace BECore::Tests
