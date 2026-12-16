#include <Common/GpuEnvironmentCases.h>
#include <SdlGpu/SdlGpuTestSupport.h>

namespace BECore::Tests {

    namespace {

        void ForEachHdrTextureBackend(FunctionRef<void(SdlGpuRendererBackend&)> body) {
            ForEachSdlGpuBackend(GpuPass::kWidth, GpuPass::kHeight, [&body](SdlGpuRendererBackend& backend, SdlGpuDriver) { body(backend); });
        }

    }  // namespace

    TEST(SdlGpuHdrTextureTest, AHalfFloatTextureKeepsItsValuesAboveOneAndItsRowOrder) {
        ForEachHdrTextureBackend([](SdlGpuRendererBackend& backend) { GpuEnvironment::ExpectAHdrTextureToKeepItsValuesAndDrawAsGiven(backend); });
    }

    TEST(SdlGpuHdrTextureTest, AnImageThatCannotBeATextureMakesNone) {
        ForEachHdrTextureBackend([](SdlGpuRendererBackend& backend) { GpuEnvironment::ExpectABadHdrImageToBeRefused(backend); });
    }

}  // namespace BECore::Tests
