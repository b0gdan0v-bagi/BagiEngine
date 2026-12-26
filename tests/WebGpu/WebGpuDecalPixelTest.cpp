#include <Common/GpuDecalCases.h>
#include <WebGpu/WebGpuTestSupport.h>

// The cases need no shader of their own: the shaders of the decals come cooked from the desktop build, as for GpuHdr's tonemap cases

namespace BECore::Tests {

    namespace {

        void WithDecalBackend(FunctionRef<void(WebGpuRendererBackend& backend)> body) {
            WithWebGpuBackend(GpuDecal::kWidth, GpuDecal::kHeight, body);
        }

    }  // namespace

    TEST(WebGpuDecalPixelTest, ADecalOfTheFloorsMaterialIsLitAsTheFloorInSunAndShadow) {
        WithDecalBackend([](WebGpuRendererBackend& backend) { GpuDecal::ExpectADecalToBeLitAsTheFloorInSunAndShadow(backend); });
    }

    TEST(WebGpuDecalPixelTest, ADecalOfTheFloorsMaterialIsLitAsTheFloorByLightsFogAndSky) {
        WithDecalBackend([](WebGpuRendererBackend& backend) { GpuDecal::ExpectADecalToBeLitAsTheFloorByLightsFogAndSky(backend); });
    }

    TEST(WebGpuDecalPixelTest, ADecalOfTheFloorsMaterialIsLitAsTheFloorInEveryPath) {
        WithDecalBackend([](WebGpuRendererBackend& backend) { GpuDecal::ExpectADecalToBeLitAsTheFloorInEveryPath(backend); });
    }

    TEST(WebGpuDecalPixelTest, ADecalLiesAsAPlaneDoes) {
        WithDecalBackend([](WebGpuRendererBackend& backend) { GpuDecal::ExpectADecalToLieAsAPlaneDoes(backend); });
    }

    TEST(WebGpuDecalPixelTest, NothingOutsideTheBoxIsTouched) {
        WithDecalBackend([](WebGpuRendererBackend& backend) { GpuDecal::ExpectNothingOutsideTheBoxToBeTouched(backend); });
    }

    TEST(WebGpuDecalPixelTest, ATurnedSurfaceFadesOut) {
        WithDecalBackend([](WebGpuRendererBackend& backend) { GpuDecal::ExpectATurnedSurfaceToFadeOut(backend); });
    }

    TEST(WebGpuDecalPixelTest, TheDistanceFadesADecal) {
        WithDecalBackend([](WebGpuRendererBackend& backend) { GpuDecal::ExpectTheDistanceToFadeADecal(backend); });
    }

    TEST(WebGpuDecalPixelTest, TheOrderSaysWhichDecalIsOnTop) {
        WithDecalBackend([](WebGpuRendererBackend& backend) { GpuDecal::ExpectTheOrderToSayWhichDecalIsOnTop(backend); });
    }

    TEST(WebGpuDecalPixelTest, WhatTakesNoneKeepsItsBytes) {
        WithDecalBackend([](WebGpuRendererBackend& backend) { GpuDecal::ExpectWhatTakesNoneToKeepItsBytes(backend); });
    }

    TEST(WebGpuDecalPixelTest, SeeThroughThingsTakeNone) {
        WithDecalBackend([](WebGpuRendererBackend& backend) { GpuDecal::ExpectSeeThroughThingsToTakeNone(backend); });
    }

    TEST(WebGpuDecalPixelTest, ABoxAroundTheCameraAndAMirroredOneDraw) {
        WithDecalBackend([](WebGpuRendererBackend& backend) { GpuDecal::ExpectABoxAroundTheCameraAndAMirroredOneToDraw(backend); });
    }

    TEST(WebGpuDecalPixelTest, MultiplyAndAddKeepTheSurfaceUnderAClearTexel) {
        WithDecalBackend([](WebGpuRendererBackend& backend) { GpuDecal::ExpectMultiplyAndAddToKeepTheSurfaceUnderAClearTexel(backend); });
    }

    TEST(WebGpuDecalPixelTest, NoSeamAlongASilhouette) {
        WithDecalBackend([](WebGpuRendererBackend& backend) { GpuDecal::ExpectNoSeamAlongASilhouette(backend); });
    }

}  // namespace BECore::Tests
