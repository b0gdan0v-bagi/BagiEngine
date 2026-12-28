#include <Common/GpuCases/GpuTestBackend.h>
#include <Common/GpuCubeCases.h>

namespace BECore::Tests {

    namespace {

        void ForEachCubeBackend(FunctionRef<void(IRenderer&)> body) {
            GpuBackend::ForEach(GpuCube::kWidth, GpuCube::kHeight, body);
        }

    }  // namespace

    TEST(BE_GPU_SUITE(CubePixelTest), ALitTexturedCubeShowsTheLambertTermOnEveryFaceTheCameraSees) {
        ForEachCubeBackend([](IRenderer& backend) { GpuCube::ExpectTheLambertTermOnEveryFaceTheCameraSees(backend); });
    }

    TEST(BE_GPU_SUITE(CubePixelTest), ATurnedCubeIsLitByItsTurnedNormalsInTheColoursOfTheLights) {
        ForEachCubeBackend([](IRenderer& backend) { GpuCube::ExpectATurnedCubeLitInTheColoursOfTheLights(backend); });
    }

    TEST(BE_GPU_SUITE(CubePixelTest), APassThatClearsTakesItsOwnColour) {
        ForEachCubeBackend([](IRenderer& backend) { GpuCube::ExpectAPassThatClearsToTakeItsOwnColour(backend); });
    }

    TEST(BE_GPU_SUITE(CubePixelTest), AFartherCubeDrawnAfterANearerOneStaysBehindIt) {
        ForEachCubeBackend([](IRenderer& backend) { GpuCube::ExpectAFartherCubeDrawnLaterToStayBehind(backend); });
    }

    TEST(BE_GPU_SUITE(CubePixelTest), A2DRectDrawnAfterThePassCoversTheCube) {
        ForEachCubeBackend([](IRenderer& backend) { GpuCube::ExpectA2DRectDrawnAfterThePassToCoverTheCube(backend); });
    }

    TEST(BE_GPU_SUITE(CubePixelTest), EveryOneOfMoreFramesThanAreInFlightShowsItsOwnConstants) {
        ForEachCubeBackend([](IRenderer& backend) { GpuCube::ExpectEveryFrameToShowItsOwnConstants(backend, GpuBackend::FramesInFlight()); });
    }

    TEST(BE_GPU_SUITE(CubePixelTest), AnEmptySceneLeavesThePlain2DPicture) {
        ForEachCubeBackend([](IRenderer& backend) { GpuCube::ExpectAnEmptySceneToLeaveThePlain2DPicture(backend); });
    }

}  // namespace BECore::Tests
