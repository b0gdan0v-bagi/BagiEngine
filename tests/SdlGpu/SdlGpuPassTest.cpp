#include <Common/GpuPassCases.h>
#include <SdlGpu/SdlGpuTestSupport.h>

namespace BECore::Tests {

    namespace {

        void ForEachPassBackend(FunctionRef<void(SdlGpuRendererBackend&)> body) {
            ForEachSdlGpuBackend(GpuPass::kWidth, GpuPass::kHeight, [&body](SdlGpuRendererBackend& backend, SdlGpuDriver) { body(backend); });
        }

    }  // namespace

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

    // A broken call that reached SDL would end the process
    TEST(SdlGpuPassTest, ABrokenCallIsDroppedWithoutHarmToTheDrawsThatFollow) {
        ForEachPassBackend([](SdlGpuRendererBackend& backend) {
            GpuPass::ExpectABrokenCallToBeDroppedWithoutHarmToTheDrawsThatFollow(backend, [&backend](IRenderTarget& target) { return ReadSdlGpuTarget(backend, target); }, [](const PixelBuffer&) {});
        });
    }

}  // namespace BECore::Tests
