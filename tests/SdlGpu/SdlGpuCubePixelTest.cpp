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

    TEST(SdlGpuCubePixelTest, EveryOneOfMoreFramesThanAreInFlightShowsItsOwnConstants) {
        ForEachCubeBackend([](SdlGpuRendererBackend& backend) { GpuCube::ExpectEveryFrameToShowItsOwnConstants(backend, SdlGpuRendererBackend::kMaxFramesInFlight); });
    }

    TEST(SdlGpuCubePixelTest, AnEmptySceneLeavesTheFramesColour) {
        ForEachCubeBackend([](SdlGpuRendererBackend& backend) {
            Renderer3D renderer3D;
            const Scene3D empty;
            backend.TakeRenderCounters();
            const PixelBuffer image = CaptureFrame(backend, GpuCube::kBackground, [&] {
                PassDesc pass;
                pass.clearColor = Color{10, 140, 70, 255};
                EXPECT_TRUE(renderer3D.Render(backend, empty, pass).has_value());
            });
            ExpectPixel(image, GpuCube::kWidth / 2, GpuCube::kHeight / 2, GpuCube::kBackground);
            GpuCube::ExpectCorners(image, GpuCube::kBackground);
            EXPECT_EQ(backend.TakeRenderCounters().primitives, 0u);
        });
    }

}  // namespace BECore::Tests
