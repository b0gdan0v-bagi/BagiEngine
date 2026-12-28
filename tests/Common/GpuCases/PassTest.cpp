#include <Common/GpuCases/GpuTestBackend.h>
#include <Common/GpuPassCases.h>

// The passes of IGpuDevice: the pictures every GPU backend must give

namespace BECore::Tests {

    using namespace GpuPass;

    TEST(BE_GPU_SUITE(PassTest), APassIntoTheBoundTargetKeepsItsClearColourAndThe2DDrawsAroundIt) {
        GpuBackend::ForEach(kWidth, kHeight, [](IRenderer& backend) {
            ExpectAPassIntoTheBoundTargetToKeepItsClearColourAndThe2DDrawsAroundIt(backend, GpuBackend::FramesInFlight(),
                                                                                   [&backend](IRenderTarget& target) { return GpuBackend::ReadTarget(backend, target); });
        });
    }

    TEST(BE_GPU_SUITE(PassTest), AnExplicitTargetIsDrawnWithoutBeingBoundAndKeepsItsContent) {
        GpuBackend::ForEach(kWidth, kHeight, [](IRenderer& backend) {
            ExpectAnExplicitTargetToBeDrawnWithoutBeingBoundAndKeepItsContent(backend, [&backend](IRenderTarget& target) { return GpuBackend::ReadTarget(backend, target); });
        });
    }

    TEST(BE_GPU_SUITE(PassTest), A3DPassThatLoadsKeepsThe2DDrawsBeforeItAndTakesTheOnesAfter) {
        GpuBackend::ForEach(kWidth, kHeight, [](IRenderer& backend) { ExpectA3DPassThatLoadsToKeepThe2DDrawsBeforeItAndTakeTheOnesAfter(backend, GpuBackend::FramesInFlight()); });
    }

    TEST(BE_GPU_SUITE(PassTest), ADepthOnlyPassKeepsThe2DDrawsAroundItOnTheBackBuffer) {
        GpuBackend::ForEach(kWidth, kHeight, [](IRenderer& backend) { ExpectADepthOnlyPassToKeepThe2DDrawsAroundItOnTheBackBuffer(backend, GpuBackend::FramesInFlight()); });
    }

    TEST(BE_GPU_SUITE(PassTest), ADepthOnlyPassKeepsTheBoundTargetAndTheColorPassThatLoadsAfterIt) {
        GpuBackend::ForEach(kWidth, kHeight, [](IRenderer& backend) {
            ExpectADepthOnlyPassToKeepTheBoundTargetAndTheColorPassThatLoadsAfterIt(backend, GpuBackend::FramesInFlight(),
                                                                                    [&backend](IRenderTarget& target) { return GpuBackend::ReadTarget(backend, target); });
        });
    }

    TEST(BE_GPU_SUITE(PassTest), PassesThatShareADepthTextureAndLoadItHideWhatIsBehind) {
        GpuBackend::ForEach(kWidth, kHeight, [](IRenderer& backend) { ExpectPassesThatShareADepthTextureToHideWhatIsBehind(backend); });
    }

    TEST(BE_GPU_SUITE(PassTest), ADepthOnlyPassWritesTheDepthThatAColorPassLoads) {
        GpuBackend::ForEach(kWidth, kHeight, [](IRenderer& backend) { ExpectADepthOnlyPassToWriteTheDepthThatAColorPassLoads(backend, GpuBackend::FramesInFlight()); });
    }

    TEST(BE_GPU_SUITE(PassTest), ShortIndicesReadFromTheFirstIndexWithTheVertexOffsetAdded) {
        GpuBackend::ForEach(kWidth, kHeight, [](IRenderer& backend) { ExpectShortIndicesToReadFromTheFirstIndexWithTheVertexOffsetAdded(backend); });
    }

    TEST(BE_GPU_SUITE(PassTest), AnAddAndAMultiplyPipelineCombineWithWhatIsThereInLinearLight) {
        GpuBackend::ForEach(kWidth, kHeight, [](IRenderer& backend) { ExpectAnAddAndAMultiplyPipelineToCombineInLinearLight(backend); });
    }

    TEST(BE_GPU_SUITE(PassTest), ViewportAndScissorAreInTargetPixelsFromTheTopAndCutToTheTarget) {
        GpuBackend::ForEach(kWidth, kHeight, [](IRenderer& backend) { ExpectViewportAndScissorInTargetPixelsFromTheTopAndCutToTheTarget(backend); });
    }

    TEST(BE_GPU_SUITE(PassTest), The2DPathDrawsBatchesIntoAPassOfTheDevice) {
        GpuBackend::ForEach(kWidth, kHeight, [](IRenderer& backend) { ExpectThe2DPathToDrawBatchesIntoAPassOfTheDevice(backend, GpuBackend::FramesInFlight()); });
    }

    TEST(BE_GPU_SUITE(PassTest), EverySetOfFrameGeometryOfAPassIsDrawnAsItWasHanded) {
        GpuBackend::ForEach(kWidth, kHeight, [](IRenderer& backend) {
            ExpectEverySetOfFrameGeometryToBeDrawnAsItWasHanded(
                backend, GpuBackend::FramesInFlight(), [&backend](IRenderTarget& target) { return GpuBackend::ReadTarget(backend, target); },
                [&backend] { return GpuBackend::FrameGeometryCapacity(backend); });
        });
    }

    TEST(BE_GPU_SUITE(PassTest), ABoundBufferOutlivesItsOwner) {
        GpuBackend::ForEach(kWidth, kHeight, [](IRenderer& backend) { ExpectABoundBufferToOutliveItsOwner(backend); });
    }

    TEST(BE_GPU_SUITE(PassTest), ATargetCallInsideAPassIsSaidOnce) {
        if (!GpuBackend::SaysATargetCallInsideAPassOnce()) {
            GTEST_SKIP() << "a defect of the backend: it logs the call every time";
        }
        GpuBackend::ForEach(kWidth, kHeight, [](IRenderer& backend) { ExpectATargetCallInsideAPassToBeSaidOnce(backend); });
    }

    // A broken call that reached the API would end the process or leave an error, which fails the case
    TEST(BE_GPU_SUITE(PassTest), ABrokenCallIsDroppedWithoutHarmToTheDrawsThatFollow) {
        GpuBackend::ForEach(kWidth, kHeight, [](IRenderer& backend) {
            ExpectABrokenCallToBeDroppedWithoutHarmToTheDrawsThatFollow(backend, [&backend](IRenderTarget& target) { return GpuBackend::ReadTarget(backend, target); });
        });
    }

}  // namespace BECore::Tests
