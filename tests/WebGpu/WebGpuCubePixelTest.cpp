#include <Common/GpuCubeCases.h>
#include <WebGpu/WebGpuTestSupport.h>

// Renderer3D's lit cube on the WebGPU backend: the pictures of the other GPU backends

namespace BECore::Tests {

    namespace {

        void WithCubeBackend(FunctionRef<void(WebGpuRendererBackend& backend)> body) {
            WithWebGpuBackend(GpuCube::kWidth, GpuCube::kHeight, body);
        }

    }  // namespace

    TEST(WebGpuCubePixelTest, ALitTexturedCubeShowsTheLambertTermOnEveryFaceTheCameraSees) {
        WithCubeBackend([](WebGpuRendererBackend& backend) { GpuCube::ExpectTheLambertTermOnEveryFaceTheCameraSees(backend); });
    }

    TEST(WebGpuCubePixelTest, ATurnedCubeIsLitByItsTurnedNormalsInTheColoursOfTheLights) {
        WithCubeBackend([](WebGpuRendererBackend& backend) { GpuCube::ExpectATurnedCubeLitInTheColoursOfTheLights(backend); });
    }

    TEST(WebGpuCubePixelTest, APassThatClearsTakesItsOwnColour) {
        WithCubeBackend([](WebGpuRendererBackend& backend) { GpuCube::ExpectAPassThatClearsToTakeItsOwnColour(backend); });
    }

    TEST(WebGpuCubePixelTest, AFartherCubeDrawnAfterANearerOneStaysBehindIt) {
        WithCubeBackend([](WebGpuRendererBackend& backend) { GpuCube::ExpectAFartherCubeDrawnLaterToStayBehind(backend); });
    }

    TEST(WebGpuCubePixelTest, A2DRectDrawnAfterThePassCoversTheCube) {
        WithCubeBackend([](WebGpuRendererBackend& backend) { GpuCube::ExpectA2DRectDrawnAfterThePassToCoverTheCube(backend); });
    }

    TEST(WebGpuCubePixelTest, EveryOneOfMoreFramesThanAreInFlightShowsItsOwnConstants) {
        WithCubeBackend([](WebGpuRendererBackend& backend) { GpuCube::ExpectEveryFrameToShowItsOwnConstants(backend, kWebGpuFramesInFlight); });
    }

    TEST(WebGpuCubePixelTest, AnEmptySceneLeavesThePlain2DPicture) {
        WithCubeBackend([](WebGpuRendererBackend& backend) { GpuCube::ExpectAnEmptySceneToLeaveThePlain2DPicture(backend); });
    }

}  // namespace BECore::Tests
