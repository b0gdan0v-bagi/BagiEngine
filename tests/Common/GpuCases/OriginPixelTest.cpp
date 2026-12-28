#include <Common/GpuCases/GpuTestBackend.h>
#include <Common/GpuOriginCases.h>

namespace BECore::Tests {

    namespace {

        void ForEachOriginBackend(FunctionRef<void(IRenderer&)> body) {
            GpuBackend::ForEach(GpuOrigin::kWidth, GpuOrigin::kHeight, body);
        }

    }  // namespace

    TEST(BE_GPU_SUITE(OriginPixelTest), AShiftOfTheOriginBetweenTwoFramesMovesNothingOnScreen) {
        ForEachOriginBackend([](IRenderer& backend) {
            // After the shift the vertices differ in their last bits, and SwiftShader (the WebGL page without a GPU) then covers a few
            // pixels of a silhouette of the box otherwise; hardware does not
            if (GpuBackend::DrawsOnSwiftShader()) {
                GTEST_SKIP() << "SwiftShader moves the edge of a silhouette by the last bits of its vertices";
            }
            GpuOrigin::ExpectAShiftBetweenTwoFramesToMoveNothing(backend);
        });
    }

    TEST(BE_GPU_SUITE(OriginPixelTest), ASceneTensOfKilometresAwayLooksAsAtTheOrigin) {
        ForEachOriginBackend([](IRenderer& backend) { GpuOrigin::ExpectASceneFarAwayToLookAsAtTheOrigin(backend); });
    }

}  // namespace BECore::Tests
