#include <BECore/Renderer/Render3D/Renderer3D.h>
#include <Common/GpuCubeCases.h>
#include <CoreVulkan/VulkanRendererBackend.h>
#include <Vulkan/VulkanTestSupport.h>

namespace BECore::Tests {

    namespace {

        using GpuCube::CubeScene;
        using GpuCube::kBackground;
        using GpuCube::kHeight;
        using GpuCube::kWidth;

        const Color kRect{250, 240, 20, 255};

        void ForEachCubeBackend(FunctionRef<void(VulkanRendererBackend&)> body) {
            ForEachOffscreenBackend(kWidth, kHeight, body);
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
        ForEachCubeBackend([](VulkanRendererBackend& backend) {
            CubeScene cube(backend);
            const Vec3 front{0.0f, 0.0f, 1.0f};
            const GpuCube::Pixel covered = GpuCube::Project(cube.scene.camera, GpuCube::FacePoint(cube.data, front, GpuCube::kQuadrantUvs[0]));
            const GpuCube::Pixel open = GpuCube::Project(cube.scene.camera, GpuCube::FacePoint(cube.data, front, GpuCube::kQuadrantUvs[3]));
            const PixelBuffer image = CaptureFrame(backend, kBackground, [&] {
                cube.Render(backend);
                backend.DrawFilledRect(static_cast<float>(covered.x) - 2.0f, static_cast<float>(covered.y) - 2.0f, 5.0f, 5.0f, kRect);
                backend.DrawFilledRect(4.0f, 4.0f, 8.0f, 8.0f, kRect);
            });
            ExpectPixel(image, covered.x, covered.y, kRect);
            ExpectPixel(image, open.x, open.y, GpuCube::Lit(cube.scene, front, GpuCube::kTexels[3], GpuCube::kWhiteTint));
            ExpectPixel(image, 8, 8, kRect);
            ExpectPixel(image, kWidth - 3, kHeight - 3, kBackground);
        });
    }

    TEST(VulkanGpuCubePixelTest, EveryOneOfMoreFramesThanAreInFlightShowsItsOwnConstants) {
        ForEachCubeBackend([](VulkanRendererBackend& backend) { GpuCube::ExpectEveryFrameToShowItsOwnConstants(backend, VulkanRendererBackend::kMaxFramesInFlight); });
    }

    TEST(VulkanGpuCubePixelTest, AnEmptySceneLeavesThePlain2DPicture) {
        ForEachCubeBackend([](VulkanRendererBackend& backend) {
            Renderer3D renderer3D;
            const Scene3D empty;
            backend.TakeRenderCounters();
            const PixelBuffer image = CaptureFrame(backend, kBackground, [&] {
                backend.DrawFilledRect(4.0f, 4.0f, 8.0f, 8.0f, kRect);
                PassDesc pass;
                pass.clearColor = Color{10, 140, 70, 255};
                EXPECT_TRUE(renderer3D.Render(backend, empty, pass).has_value());
                backend.DrawFilledRect(40.0f, 40.0f, 8.0f, 8.0f, kRect);
            });
            ExpectPixel(image, 8, 8, kRect);
            ExpectPixel(image, 44, 44, kRect);
            GpuCube::ExpectCorners(image, kBackground);
            EXPECT_EQ(backend.TakeRenderCounters().primitives, 2u);
        });
    }

}  // namespace BECore::Tests
