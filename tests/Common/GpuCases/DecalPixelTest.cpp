#include <Common/GpuCases/GpuTestBackend.h>
#include <Common/GpuDecalCases.h>

// The cases need no shader of their own: a page has the shaders of the decals cooked by the desktop build

namespace BECore::Tests {

    namespace {

        void ForEachDecalBackend(FunctionRef<void(IRenderer& backend)> body) {
            GpuBackend::ForEach(GpuDecal::kWidth, GpuDecal::kHeight, body);
        }

    }  // namespace

    TEST(BE_GPU_SUITE(DecalPixelTest), ADecalOfTheFloorsMaterialIsLitAsTheFloorInSunAndShadow) {
        ForEachDecalBackend([](IRenderer& backend) { GpuDecal::ExpectADecalToBeLitAsTheFloorInSunAndShadow(backend); });
    }

    TEST(BE_GPU_SUITE(DecalPixelTest), ADecalOfTheFloorsMaterialIsLitAsTheFloorByLightsFogAndSky) {
        ForEachDecalBackend([](IRenderer& backend) { GpuDecal::ExpectADecalToBeLitAsTheFloorByLightsFogAndSky(backend); });
    }

    TEST(BE_GPU_SUITE(DecalPixelTest), ADecalOfTheFloorsMaterialIsLitAsTheFloorInEveryPath) {
        ForEachDecalBackend([](IRenderer& backend) { GpuDecal::ExpectADecalToBeLitAsTheFloorInEveryPath(backend); });
    }

    TEST(BE_GPU_SUITE(DecalPixelTest), ADecalLiesAsAPlaneDoes) {
        ForEachDecalBackend([](IRenderer& backend) { GpuDecal::ExpectADecalToLieAsAPlaneDoes(backend); });
    }

    TEST(BE_GPU_SUITE(DecalPixelTest), NothingOutsideTheBoxIsTouched) {
        ForEachDecalBackend([](IRenderer& backend) { GpuDecal::ExpectNothingOutsideTheBoxToBeTouched(backend); });
    }

    TEST(BE_GPU_SUITE(DecalPixelTest), ATurnedSurfaceFadesOut) {
        ForEachDecalBackend([](IRenderer& backend) { GpuDecal::ExpectATurnedSurfaceToFadeOut(backend); });
    }

    TEST(BE_GPU_SUITE(DecalPixelTest), TheDistanceFadesADecal) {
        ForEachDecalBackend([](IRenderer& backend) { GpuDecal::ExpectTheDistanceToFadeADecal(backend); });
    }

    TEST(BE_GPU_SUITE(DecalPixelTest), TheOrderSaysWhichDecalIsOnTop) {
        ForEachDecalBackend([](IRenderer& backend) { GpuDecal::ExpectTheOrderToSayWhichDecalIsOnTop(backend); });
    }

    TEST(BE_GPU_SUITE(DecalPixelTest), WhatTakesNoneKeepsItsBytes) {
        ForEachDecalBackend([](IRenderer& backend) { GpuDecal::ExpectWhatTakesNoneToKeepItsBytes(backend); });
    }

    TEST(BE_GPU_SUITE(DecalPixelTest), SeeThroughThingsTakeNone) {
        ForEachDecalBackend([](IRenderer& backend) { GpuDecal::ExpectSeeThroughThingsToTakeNone(backend); });
    }

    TEST(BE_GPU_SUITE(DecalPixelTest), ABoxAroundTheCameraAndAMirroredOneDraw) {
        ForEachDecalBackend([](IRenderer& backend) { GpuDecal::ExpectABoxAroundTheCameraAndAMirroredOneToDraw(backend); });
    }

    TEST(BE_GPU_SUITE(DecalPixelTest), MultiplyAndAddKeepTheSurfaceUnderAClearTexel) {
        ForEachDecalBackend([](IRenderer& backend) { GpuDecal::ExpectMultiplyAndAddToKeepTheSurfaceUnderAClearTexel(backend); });
    }

    TEST(BE_GPU_SUITE(DecalPixelTest), NoSeamAlongASilhouette) {
        ForEachDecalBackend([](IRenderer& backend) { GpuDecal::ExpectNoSeamAlongASilhouette(backend); });
    }

}  // namespace BECore::Tests
