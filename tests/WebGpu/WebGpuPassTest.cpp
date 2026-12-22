#include <Common/GpuPassCases.h>
#include <WebGpu/WebGpuTestSupport.h>

// The passes of IGpuDevice on the WebGPU backend: the pictures of the other GPU backends

namespace BECore::Tests {

    using namespace GpuPass;

    namespace {

        void WithPassBackend(FunctionRef<void(WebGpuRendererBackend& backend)> body) {
            WithWebGpuBackend(kWidth, kHeight, body);
        }

        auto ReadTargetsOf(WebGpuRendererBackend& backend) {
            return [&backend](IRenderTarget& target) { return ReadWebGpuTarget(backend, target); };
        }

    }  // namespace

    TEST(WebGpuPassTest, APassIntoTheBoundTargetKeepsItsClearColourAndThe2DDrawsAroundIt) {
        WithPassBackend([](WebGpuRendererBackend& backend) { ExpectAPassIntoTheBoundTargetToKeepItsClearColourAndThe2DDrawsAroundIt(backend, kWebGpuFramesInFlight, ReadTargetsOf(backend)); });
    }

    TEST(WebGpuPassTest, AnExplicitTargetIsDrawnWithoutBeingBoundAndKeepsItsContent) {
        WithPassBackend([](WebGpuRendererBackend& backend) { ExpectAnExplicitTargetToBeDrawnWithoutBeingBoundAndKeepItsContent(backend, ReadTargetsOf(backend)); });
    }

    TEST(WebGpuPassTest, A3DPassThatLoadsKeepsThe2DDrawsBeforeItAndTakesTheOnesAfter) {
        WithPassBackend([](WebGpuRendererBackend& backend) { ExpectA3DPassThatLoadsToKeepThe2DDrawsBeforeItAndTakeTheOnesAfter(backend, kWebGpuFramesInFlight); });
    }

    TEST(WebGpuPassTest, ADepthOnlyPassKeepsThe2DDrawsAroundItOnTheBackBuffer) {
        WithPassBackend([](WebGpuRendererBackend& backend) { ExpectADepthOnlyPassToKeepThe2DDrawsAroundItOnTheBackBuffer(backend, kWebGpuFramesInFlight); });
    }

    TEST(WebGpuPassTest, ADepthOnlyPassKeepsTheBoundTargetAndTheColorPassThatLoadsAfterIt) {
        WithPassBackend([](WebGpuRendererBackend& backend) { ExpectADepthOnlyPassToKeepTheBoundTargetAndTheColorPassThatLoadsAfterIt(backend, kWebGpuFramesInFlight, ReadTargetsOf(backend)); });
    }

    TEST(WebGpuPassTest, ADepthOnlyPassWritesTheDepthThatAColorPassLoads) {
        WithPassBackend([](WebGpuRendererBackend& backend) { ExpectADepthOnlyPassToWriteTheDepthThatAColorPassLoads(backend, kWebGpuFramesInFlight); });
    }

    TEST(WebGpuPassTest, PassesThatShareADepthTextureAndLoadItHideWhatIsBehind) {
        WithPassBackend([](WebGpuRendererBackend& backend) { ExpectPassesThatShareADepthTextureToHideWhatIsBehind(backend); });
    }

    TEST(WebGpuPassTest, ShortIndicesReadFromTheFirstIndexWithTheVertexOffsetAdded) {
        WithPassBackend([](WebGpuRendererBackend& backend) { ExpectShortIndicesToReadFromTheFirstIndexWithTheVertexOffsetAdded(backend); });
    }

    TEST(WebGpuPassTest, AnAddAndAMultiplyPipelineCombineWithWhatIsThereInLinearLight) {
        WithPassBackend([](WebGpuRendererBackend& backend) { ExpectAnAddAndAMultiplyPipelineToCombineInLinearLight(backend); });
    }

    TEST(WebGpuPassTest, ViewportAndScissorAreInTargetPixelsFromTheTopAndCutToTheTarget) {
        WithPassBackend([](WebGpuRendererBackend& backend) { ExpectViewportAndScissorInTargetPixelsFromTheTopAndCutToTheTarget(backend); });
    }

    TEST(WebGpuPassTest, The2DPathDrawsBatchesIntoAPassOfTheDevice) {
        WithPassBackend([](WebGpuRendererBackend& backend) { ExpectThe2DPathToDrawBatchesIntoAPassOfTheDevice(backend, kWebGpuFramesInFlight); });
    }

    TEST(WebGpuPassTest, EverySetOfFrameGeometryOfAPassIsDrawnAsItWasHanded) {
        WithPassBackend([](WebGpuRendererBackend& backend) {
            ExpectEverySetOfFrameGeometryToBeDrawnAsItWasHanded(backend, kWebGpuFramesInFlight, ReadTargetsOf(backend),
                                                                [&backend] { return static_cast<WebGpuDevice*>(backend.GetGpuDevice())->GetFrameGeometryCapacity(); });
        });
    }

    // A broken call that reached the API would be an error of the device, which fails the case
    TEST(WebGpuPassTest, ABrokenCallIsDroppedWithoutHarmToTheDrawsThatFollow) {
        WithPassBackend([](WebGpuRendererBackend& backend) { ExpectABrokenCallToBeDroppedWithoutHarmToTheDrawsThatFollow(backend, ReadTargetsOf(backend)); });
    }

    TEST(WebGpuPassTest, ATargetCallInsideAPassOfTheDeviceIsSaidOnce) {
        WithPassBackend([](WebGpuRendererBackend& backend) { ExpectATargetCallInsideAPassToBeSaidOnce(backend); });
    }

}  // namespace BECore::Tests
