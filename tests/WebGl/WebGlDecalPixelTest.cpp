#include <Common/GpuDecalCases.h>
#include <WebGl/WebGlTestSupport.h>

// The cases need no shader of their own: the shaders of the decals come cooked from the desktop build, as for GpuHdr's tonemap cases

namespace BECore::Tests {

    namespace {

        void WithDecalBackend(FunctionRef<void(WebGlRendererBackend& backend)> body) {
            WithWebGlBackend(GpuDecal::kWidth, GpuDecal::kHeight, body);
        }

    }  // namespace

    TEST(WebGlDecalPixelTest, ADecalOfTheFloorsMaterialIsLitAsTheFloorInSunAndShadow) {
        WithDecalBackend([](WebGlRendererBackend& backend) { GpuDecal::ExpectADecalToBeLitAsTheFloorInSunAndShadow(backend); });
    }

    TEST(WebGlDecalPixelTest, ADecalOfTheFloorsMaterialIsLitAsTheFloorByLightsFogAndSky) {
        WithDecalBackend([](WebGlRendererBackend& backend) { GpuDecal::ExpectADecalToBeLitAsTheFloorByLightsFogAndSky(backend); });
    }

    TEST(WebGlDecalPixelTest, ADecalOfTheFloorsMaterialIsLitAsTheFloorInEveryPath) {
        WithDecalBackend([](WebGlRendererBackend& backend) { GpuDecal::ExpectADecalToBeLitAsTheFloorInEveryPath(backend); });
    }

    TEST(WebGlDecalPixelTest, ADecalLiesAsAPlaneDoes) {
        WithDecalBackend([](WebGlRendererBackend& backend) { GpuDecal::ExpectADecalToLieAsAPlaneDoes(backend); });
    }

    TEST(WebGlDecalPixelTest, NothingOutsideTheBoxIsTouched) {
        WithDecalBackend([](WebGlRendererBackend& backend) { GpuDecal::ExpectNothingOutsideTheBoxToBeTouched(backend); });
    }

    TEST(WebGlDecalPixelTest, ATurnedSurfaceFadesOut) {
        WithDecalBackend([](WebGlRendererBackend& backend) { GpuDecal::ExpectATurnedSurfaceToFadeOut(backend); });
    }

    TEST(WebGlDecalPixelTest, TheDistanceFadesADecal) {
        WithDecalBackend([](WebGlRendererBackend& backend) { GpuDecal::ExpectTheDistanceToFadeADecal(backend); });
    }

    TEST(WebGlDecalPixelTest, TheOrderSaysWhichDecalIsOnTop) {
        WithDecalBackend([](WebGlRendererBackend& backend) { GpuDecal::ExpectTheOrderToSayWhichDecalIsOnTop(backend); });
    }

    TEST(WebGlDecalPixelTest, WhatTakesNoneKeepsItsBytes) {
        WithDecalBackend([](WebGlRendererBackend& backend) { GpuDecal::ExpectWhatTakesNoneToKeepItsBytes(backend); });
    }

    TEST(WebGlDecalPixelTest, SeeThroughThingsTakeNone) {
        WithDecalBackend([](WebGlRendererBackend& backend) { GpuDecal::ExpectSeeThroughThingsToTakeNone(backend); });
    }

    TEST(WebGlDecalPixelTest, ABoxAroundTheCameraAndAMirroredOneDraw) {
        WithDecalBackend([](WebGlRendererBackend& backend) { GpuDecal::ExpectABoxAroundTheCameraAndAMirroredOneToDraw(backend); });
    }

    TEST(WebGlDecalPixelTest, MultiplyAndAddKeepTheSurfaceUnderAClearTexel) {
        WithDecalBackend([](WebGlRendererBackend& backend) { GpuDecal::ExpectMultiplyAndAddToKeepTheSurfaceUnderAClearTexel(backend); });
    }

    TEST(WebGlDecalPixelTest, NoSeamAlongASilhouette) {
        WithDecalBackend([](WebGlRendererBackend& backend) { GpuDecal::ExpectNoSeamAlongASilhouette(backend); });
    }

}  // namespace BECore::Tests
