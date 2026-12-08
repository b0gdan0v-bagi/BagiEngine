#include <Common/GpuPassCases.h>
#include <WebGl/WebGlTestSupport.h>

// The passes of IGpuDevice on the WebGL backend: the pictures of the other GPU backends

namespace BECore::Tests {

    using namespace GpuPass;

    namespace {

        void WithPassBackend(FunctionRef<void(WebGlRendererBackend& backend)> body) {
            WithWebGlBackend(kWidth, kHeight, body);
        }

        PixelBuffer ReadTarget(IRenderTarget& target) {
            return ReadWebGlTarget(target);
        }

    }  // namespace

    TEST(WebGlPassTest, APassIntoTheBoundTargetKeepsItsClearColourAndThe2DDrawsAroundIt) {
        WithPassBackend([](WebGlRendererBackend& backend) { ExpectAPassIntoTheBoundTargetToKeepItsClearColourAndThe2DDrawsAroundIt(backend, kWebGlFramesInFlight, &ReadTarget); });
    }

    TEST(WebGlPassTest, AnExplicitTargetIsDrawnWithoutBeingBoundAndKeepsItsContent) {
        WithPassBackend([](WebGlRendererBackend& backend) { ExpectAnExplicitTargetToBeDrawnWithoutBeingBoundAndKeepItsContent(backend, &ReadTarget); });
    }

    TEST(WebGlPassTest, A3DPassThatLoadsKeepsThe2DDrawsBeforeItAndTakesTheOnesAfter) {
        WithPassBackend([](WebGlRendererBackend& backend) { ExpectA3DPassThatLoadsToKeepThe2DDrawsBeforeItAndTakeTheOnesAfter(backend, kWebGlFramesInFlight); });
    }

    TEST(WebGlPassTest, ADepthOnlyPassKeepsThe2DDrawsAroundItOnTheBackBuffer) {
        WithPassBackend([](WebGlRendererBackend& backend) { ExpectADepthOnlyPassToKeepThe2DDrawsAroundItOnTheBackBuffer(backend, kWebGlFramesInFlight); });
    }

    TEST(WebGlPassTest, ADepthOnlyPassKeepsTheBoundTargetAndTheColorPassThatLoadsAfterIt) {
        WithPassBackend([](WebGlRendererBackend& backend) { ExpectADepthOnlyPassToKeepTheBoundTargetAndTheColorPassThatLoadsAfterIt(backend, kWebGlFramesInFlight, &ReadTarget); });
    }

    TEST(WebGlPassTest, ADepthOnlyPassWritesTheDepthThatAColorPassLoads) {
        WithPassBackend([](WebGlRendererBackend& backend) { ExpectADepthOnlyPassToWriteTheDepthThatAColorPassLoads(backend, kWebGlFramesInFlight); });
    }

    TEST(WebGlPassTest, PassesThatShareADepthTextureAndLoadItHideWhatIsBehind) {
        WithPassBackend([](WebGlRendererBackend& backend) { ExpectPassesThatShareADepthTextureToHideWhatIsBehind(backend); });
    }

    TEST(WebGlPassTest, ShortIndicesReadFromTheFirstIndexWithTheVertexOffsetAdded) {
        WithPassBackend([](WebGlRendererBackend& backend) { ExpectShortIndicesToReadFromTheFirstIndexWithTheVertexOffsetAdded(backend); });
    }

    TEST(WebGlPassTest, AnAddAndAMultiplyPipelineCombineWithWhatIsThereInLinearLight) {
        WithPassBackend([](WebGlRendererBackend& backend) { ExpectAnAddAndAMultiplyPipelineToCombineInLinearLight(backend); });
    }

    TEST(WebGlPassTest, ViewportAndScissorAreInTargetPixelsFromTheTopAndCutToTheTarget) {
        WithPassBackend([](WebGlRendererBackend& backend) { ExpectViewportAndScissorInTargetPixelsFromTheTopAndCutToTheTarget(backend); });
    }

    TEST(WebGlPassTest, The2DPathDrawsBatchesIntoAPassOfTheDevice) {
        WithPassBackend([](WebGlRendererBackend& backend) { ExpectThe2DPathToDrawBatchesIntoAPassOfTheDevice(backend, kWebGlFramesInFlight); });
    }

    TEST(WebGlPassTest, EverySetOfFrameGeometryOfAPassIsDrawnAsItWasHanded) {
        WithPassBackend([](WebGlRendererBackend& backend) {
            ExpectEverySetOfFrameGeometryToBeDrawnAsItWasHanded(backend, kWebGlFramesInFlight, &ReadTarget,
                                                                [&backend] { return static_cast<WebGlDevice*>(backend.GetGpuDevice())->GetFrameGeometryCapacity(); });
        });
    }

    // A broken call that reached GL would leave an error, which fails the run
    TEST(WebGlPassTest, ABrokenCallIsDroppedWithoutHarmToTheDrawsThatFollow) {
        WithPassBackend([](WebGlRendererBackend& backend) { ExpectABrokenCallToBeDroppedWithoutHarmToTheDrawsThatFollow(backend, &ReadTarget); });
    }

    // WebGL's own rules: no vertex offset at a draw, and a deleted buffer is no buffer even while a draw has it bound
    TEST(WebGlPassTest, ABoundBufferOutlivesItsOwnerAndAnOffsetBeforeTheVerticesIsDropped) {
        WithPassBackend([](WebGlRendererBackend& backend) {
            const Painter painter(backend, false);
            ASSERT_TRUE(painter.device);

            const PixelBuffer image = CaptureFrame(backend, kBackground, [&] {
                painter.device->BeginPass(LoadingPass(nullptr));
                painter.Bind(kOrange);
                {
                    const IntrusivePtr<Mesh> leftHalf = painter.Quad(-1.0f, -1.0f, 0.0f, 1.0f);
                    ASSERT_TRUE(leftHalf);
                    painter.device->SetVertexBuffer(leftHalf->GetVertexBuffer());
                    painter.device->SetIndexBuffer(leftHalf->GetIndexBuffer(), Mesh::GetIndexType());
                }
                painter.device->DrawIndexed(kQuadIndexCount, 0, 0);
                const DrawConstants green{Mat4::Identity(), ColorToLinear(kGreen)};
                painter.device->SetConstants(ConstantsSlot::Draw, BytesOf(green));
                painter.device->DrawIndexed(kQuadIndexCount, 0, -4);
                painter.device->EndPass();
            });
            ExpectPixel(image, 16, 24, kOrange);
            ExpectPixel(image, 48, 24, kBackground);
        });
    }

}  // namespace BECore::Tests
