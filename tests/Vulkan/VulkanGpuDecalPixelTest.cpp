#include <Common/GpuDecalCases.h>
#include <CoreVulkan/VulkanRendererBackend.h>
#include <Vulkan/VulkanTestSupport.h>

namespace BECore::Tests {

    namespace {

        void ForEachDecalBackend(FunctionRef<void(VulkanRendererBackend& backend)> body) {
            ForEachOffscreenBackend(GpuDecal::kWidth, GpuDecal::kHeight, body);
        }

    }  // namespace

    TEST(VulkanGpuDecalPixelTest, ADecalOfTheFloorsMaterialIsLitAsTheFloorInSunAndShadow) {
        ForEachDecalBackend([](VulkanRendererBackend& backend) { GpuDecal::ExpectADecalToBeLitAsTheFloorInSunAndShadow(backend); });
    }

    TEST(VulkanGpuDecalPixelTest, ADecalOfTheFloorsMaterialIsLitAsTheFloorByLightsFogAndSky) {
        ForEachDecalBackend([](VulkanRendererBackend& backend) { GpuDecal::ExpectADecalToBeLitAsTheFloorByLightsFogAndSky(backend); });
    }

    TEST(VulkanGpuDecalPixelTest, ADecalOfTheFloorsMaterialIsLitAsTheFloorInEveryPath) {
        ForEachDecalBackend([](VulkanRendererBackend& backend) { GpuDecal::ExpectADecalToBeLitAsTheFloorInEveryPath(backend); });
    }

    TEST(VulkanGpuDecalPixelTest, ADecalLiesAsAPlaneDoes) {
        ForEachDecalBackend([](VulkanRendererBackend& backend) { GpuDecal::ExpectADecalToLieAsAPlaneDoes(backend); });
    }

    TEST(VulkanGpuDecalPixelTest, NothingOutsideTheBoxIsTouched) {
        ForEachDecalBackend([](VulkanRendererBackend& backend) { GpuDecal::ExpectNothingOutsideTheBoxToBeTouched(backend); });
    }

    TEST(VulkanGpuDecalPixelTest, ATurnedSurfaceFadesOut) {
        ForEachDecalBackend([](VulkanRendererBackend& backend) { GpuDecal::ExpectATurnedSurfaceToFadeOut(backend); });
    }

    TEST(VulkanGpuDecalPixelTest, TheDistanceFadesADecal) {
        ForEachDecalBackend([](VulkanRendererBackend& backend) { GpuDecal::ExpectTheDistanceToFadeADecal(backend); });
    }

    TEST(VulkanGpuDecalPixelTest, TheOrderSaysWhichDecalIsOnTop) {
        ForEachDecalBackend([](VulkanRendererBackend& backend) { GpuDecal::ExpectTheOrderToSayWhichDecalIsOnTop(backend); });
    }

    TEST(VulkanGpuDecalPixelTest, WhatTakesNoneKeepsItsBytes) {
        ForEachDecalBackend([](VulkanRendererBackend& backend) { GpuDecal::ExpectWhatTakesNoneToKeepItsBytes(backend); });
    }

    TEST(VulkanGpuDecalPixelTest, SeeThroughThingsTakeNone) {
        ForEachDecalBackend([](VulkanRendererBackend& backend) { GpuDecal::ExpectSeeThroughThingsToTakeNone(backend); });
    }

    TEST(VulkanGpuDecalPixelTest, ABoxAroundTheCameraAndAMirroredOneDraw) {
        ForEachDecalBackend([](VulkanRendererBackend& backend) { GpuDecal::ExpectABoxAroundTheCameraAndAMirroredOneToDraw(backend); });
    }

    TEST(VulkanGpuDecalPixelTest, MultiplyAndAddKeepTheSurfaceUnderAClearTexel) {
        ForEachDecalBackend([](VulkanRendererBackend& backend) { GpuDecal::ExpectMultiplyAndAddToKeepTheSurfaceUnderAClearTexel(backend); });
    }

    TEST(VulkanGpuDecalPixelTest, NoSeamAlongASilhouette) {
        ForEachDecalBackend([](VulkanRendererBackend& backend) { GpuDecal::ExpectNoSeamAlongASilhouette(backend); });
    }

}  // namespace BECore::Tests
