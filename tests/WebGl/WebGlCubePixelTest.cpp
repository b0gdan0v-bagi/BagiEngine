#include <Common/GpuCubeCases.h>
#include <WebGl/WebGlTestSupport.h>

// Renderer3D's lit cube on the WebGL backend: the pictures of the other GPU backends

namespace BECore::Tests {

    namespace {

        void WithCubeBackend(FunctionRef<void(WebGlRendererBackend& backend)> body) {
            WithWebGlBackend(GpuCube::kWidth, GpuCube::kHeight, body);
        }

    }  // namespace

    TEST(WebGlCubePixelTest, ALitTexturedCubeShowsTheLambertTermOnEveryFaceTheCameraSees) {
        WithCubeBackend([](WebGlRendererBackend& backend) { GpuCube::ExpectTheLambertTermOnEveryFaceTheCameraSees(backend); });
    }

    TEST(WebGlCubePixelTest, ATurnedCubeIsLitByItsTurnedNormalsInTheColoursOfTheLights) {
        WithCubeBackend([](WebGlRendererBackend& backend) { GpuCube::ExpectATurnedCubeLitInTheColoursOfTheLights(backend); });
    }

    TEST(WebGlCubePixelTest, APassThatClearsTakesItsOwnColour) {
        WithCubeBackend([](WebGlRendererBackend& backend) { GpuCube::ExpectAPassThatClearsToTakeItsOwnColour(backend); });
    }

    TEST(WebGlCubePixelTest, AFartherCubeDrawnAfterANearerOneStaysBehindIt) {
        WithCubeBackend([](WebGlRendererBackend& backend) { GpuCube::ExpectAFartherCubeDrawnLaterToStayBehind(backend); });
    }

    TEST(WebGlCubePixelTest, A2DRectDrawnAfterThePassCoversTheCube) {
        WithCubeBackend([](WebGlRendererBackend& backend) { GpuCube::ExpectA2DRectDrawnAfterThePassToCoverTheCube(backend); });
    }

    TEST(WebGlCubePixelTest, EveryOneOfMoreFramesThanAreInFlightShowsItsOwnConstants) {
        WithCubeBackend([](WebGlRendererBackend& backend) { GpuCube::ExpectEveryFrameToShowItsOwnConstants(backend, kWebGlFramesInFlight); });
    }

    TEST(WebGlCubePixelTest, AnEmptySceneLeavesThePlain2DPicture) {
        WithCubeBackend([](WebGlRendererBackend& backend) { GpuCube::ExpectAnEmptySceneToLeaveThePlain2DPicture(backend); });
    }

}  // namespace BECore::Tests
