#include <Common/GpuPassCases.h>
#include <SdlGpu/SdlGpuTestSupport.h>

namespace BECore::Tests {

    namespace {

        void ForEachPassBackend(FunctionRef<void(SdlGpuRendererBackend&)> body) {
            ForEachSdlGpuBackend(GpuPass::kWidth, GpuPass::kHeight, [&body](SdlGpuRendererBackend& backend, SdlGpuDriver) { body(backend); });
        }

    }  // namespace

    TEST(SdlGpuPassTest, APassIntoTheBoundTargetKeepsItsClearColourAndThe2DDrawsAroundIt) {
        ForEachPassBackend([](SdlGpuRendererBackend& backend) {
            GpuPass::ExpectAPassIntoTheBoundTargetToKeepItsClearColourAndThe2DDrawsAroundIt(backend, SdlGpuRendererBackend::kMaxFramesInFlight,
                                                                                            [&backend](IRenderTarget& target) { return ReadSdlGpuTarget(backend, target); });
        });
    }

    TEST(SdlGpuPassTest, A3DPassThatLoadsKeepsThe2DDrawsBeforeItAndTakesTheOnesAfter) {
        ForEachPassBackend([](SdlGpuRendererBackend& backend) { GpuPass::ExpectA3DPassThatLoadsToKeepThe2DDrawsBeforeItAndTakeTheOnesAfter(backend, SdlGpuRendererBackend::kMaxFramesInFlight); });
    }

    TEST(SdlGpuPassTest, ADepthOnlyPassKeepsThe2DDrawsAroundItOnTheBackBuffer) {
        ForEachPassBackend([](SdlGpuRendererBackend& backend) { GpuPass::ExpectADepthOnlyPassToKeepThe2DDrawsAroundItOnTheBackBuffer(backend, SdlGpuRendererBackend::kMaxFramesInFlight); });
    }

    TEST(SdlGpuPassTest, ADepthOnlyPassKeepsTheBoundTargetAndTheColorPassThatLoadsAfterIt) {
        ForEachPassBackend([](SdlGpuRendererBackend& backend) {
            GpuPass::ExpectADepthOnlyPassToKeepTheBoundTargetAndTheColorPassThatLoadsAfterIt(backend, SdlGpuRendererBackend::kMaxFramesInFlight,
                                                                                             [&backend](IRenderTarget& target) { return ReadSdlGpuTarget(backend, target); });
        });
    }

    TEST(SdlGpuPassTest, PassesThatShareADepthTextureAndLoadItHideWhatIsBehind) {
        ForEachPassBackend([](SdlGpuRendererBackend& backend) { GpuPass::ExpectPassesThatShareADepthTextureToHideWhatIsBehind(backend); });
    }

    TEST(SdlGpuPassTest, ADepthOnlyPassWritesTheDepthThatAColorPassLoads) {
        ForEachPassBackend([](SdlGpuRendererBackend& backend) { GpuPass::ExpectADepthOnlyPassToWriteTheDepthThatAColorPassLoads(backend, SdlGpuRendererBackend::kMaxFramesInFlight); });
    }

    TEST(SdlGpuPassTest, ShortIndicesReadFromTheFirstIndexWithTheVertexOffsetAdded) {
        ForEachPassBackend([](SdlGpuRendererBackend& backend) { GpuPass::ExpectShortIndicesToReadFromTheFirstIndexWithTheVertexOffsetAdded(backend); });
    }

    TEST(SdlGpuPassTest, AnAddAndAMultiplyPipelineCombineWithWhatIsThereInLinearLight) {
        ForEachPassBackend([](SdlGpuRendererBackend& backend) { GpuPass::ExpectAnAddAndAMultiplyPipelineToCombineInLinearLight(backend); });
    }

    TEST(SdlGpuPassTest, ViewportAndScissorAreInTargetPixelsFromTheTopAndCutToTheTarget) {
        ForEachPassBackend([](SdlGpuRendererBackend& backend) { GpuPass::ExpectViewportAndScissorInTargetPixelsFromTheTopAndCutToTheTarget(backend); });
    }

    TEST(SdlGpuPassTest, The2DPathDrawsBatchesIntoAPassOfTheDevice) {
        ForEachPassBackend([](SdlGpuRendererBackend& backend) { GpuPass::ExpectThe2DPathToDrawBatchesIntoAPassOfTheDevice(backend, SdlGpuRendererBackend::kMaxFramesInFlight); });
    }

    TEST(SdlGpuPassTest, EverySetOfFrameGeometryOfAPassIsDrawnAsItWasHanded) {
        ForEachPassBackend([](SdlGpuRendererBackend& backend) {
            GpuPass::ExpectEverySetOfFrameGeometryToBeDrawnAsItWasHanded(
                backend, SdlGpuRendererBackend::kMaxFramesInFlight, [&backend](IRenderTarget& target) { return ReadSdlGpuTarget(backend, target); },
                [&backend] { return static_cast<SdlGpuDevice&>(*backend.GetGpuDevice()).GetFrameGeometryCapacity(); });
        });
    }

    // A broken call that reached SDL would end the process
    TEST(SdlGpuPassTest, ABrokenCallIsDroppedWithoutHarmToTheDrawsThatFollow) {
        ForEachPassBackend([](SdlGpuRendererBackend& backend) {
            GpuPass::ExpectABrokenCallToBeDroppedWithoutHarmToTheDrawsThatFollow(backend, [&backend](IRenderTarget& target) { return ReadSdlGpuTarget(backend, target); });
        });
    }

}  // namespace BECore::Tests
