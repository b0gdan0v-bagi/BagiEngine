#include <Common/GpuDecalCases.h>
#include <SdlGpu/SdlGpuTestSupport.h>

namespace BECore::Tests {

    namespace {

        void ForEachDecalBackend(FunctionRef<void(SdlGpuRendererBackend& backend)> body) {
            ForEachSdlGpuBackend(GpuDecal::kWidth, GpuDecal::kHeight, [&body](SdlGpuRendererBackend& backend, SdlGpuDriver) { body(backend); });
        }

    }  // namespace

    TEST(SdlGpuDecalPixelTest, ADecalOfTheFloorsMaterialIsLitAsTheFloorInSunAndShadow) {
        ForEachDecalBackend([](SdlGpuRendererBackend& backend) { GpuDecal::ExpectADecalToBeLitAsTheFloorInSunAndShadow(backend); });
    }

    TEST(SdlGpuDecalPixelTest, ADecalOfTheFloorsMaterialIsLitAsTheFloorByLightsFogAndSky) {
        ForEachDecalBackend([](SdlGpuRendererBackend& backend) { GpuDecal::ExpectADecalToBeLitAsTheFloorByLightsFogAndSky(backend); });
    }

    TEST(SdlGpuDecalPixelTest, ADecalOfTheFloorsMaterialIsLitAsTheFloorInEveryPath) {
        ForEachDecalBackend([](SdlGpuRendererBackend& backend) { GpuDecal::ExpectADecalToBeLitAsTheFloorInEveryPath(backend); });
    }

    TEST(SdlGpuDecalPixelTest, ADecalLiesAsAPlaneDoes) {
        ForEachDecalBackend([](SdlGpuRendererBackend& backend) { GpuDecal::ExpectADecalToLieAsAPlaneDoes(backend); });
    }

    TEST(SdlGpuDecalPixelTest, NothingOutsideTheBoxIsTouched) {
        ForEachDecalBackend([](SdlGpuRendererBackend& backend) { GpuDecal::ExpectNothingOutsideTheBoxToBeTouched(backend); });
    }

    TEST(SdlGpuDecalPixelTest, ATurnedSurfaceFadesOut) {
        ForEachDecalBackend([](SdlGpuRendererBackend& backend) { GpuDecal::ExpectATurnedSurfaceToFadeOut(backend); });
    }

    TEST(SdlGpuDecalPixelTest, TheDistanceFadesADecal) {
        ForEachDecalBackend([](SdlGpuRendererBackend& backend) { GpuDecal::ExpectTheDistanceToFadeADecal(backend); });
    }

    TEST(SdlGpuDecalPixelTest, TheOrderSaysWhichDecalIsOnTop) {
        ForEachDecalBackend([](SdlGpuRendererBackend& backend) { GpuDecal::ExpectTheOrderToSayWhichDecalIsOnTop(backend); });
    }

    TEST(SdlGpuDecalPixelTest, WhatTakesNoneKeepsItsBytes) {
        ForEachDecalBackend([](SdlGpuRendererBackend& backend) { GpuDecal::ExpectWhatTakesNoneToKeepItsBytes(backend); });
    }

    TEST(SdlGpuDecalPixelTest, SeeThroughThingsTakeNone) {
        ForEachDecalBackend([](SdlGpuRendererBackend& backend) { GpuDecal::ExpectSeeThroughThingsToTakeNone(backend); });
    }

    TEST(SdlGpuDecalPixelTest, ABoxAroundTheCameraAndAMirroredOneDraw) {
        ForEachDecalBackend([](SdlGpuRendererBackend& backend) { GpuDecal::ExpectABoxAroundTheCameraAndAMirroredOneToDraw(backend); });
    }

    TEST(SdlGpuDecalPixelTest, MultiplyAndAddKeepTheSurfaceUnderAClearTexel) {
        ForEachDecalBackend([](SdlGpuRendererBackend& backend) { GpuDecal::ExpectMultiplyAndAddToKeepTheSurfaceUnderAClearTexel(backend); });
    }

    TEST(SdlGpuDecalPixelTest, NoSeamAlongASilhouette) {
        ForEachDecalBackend([](SdlGpuRendererBackend& backend) { GpuDecal::ExpectNoSeamAlongASilhouette(backend); });
    }

}  // namespace BECore::Tests
