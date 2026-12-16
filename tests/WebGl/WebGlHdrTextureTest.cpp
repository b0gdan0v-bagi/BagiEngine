#include <Common/GpuEnvironmentCases.h>
#include <WebGl/WebGlTestSupport.h>

namespace BECore::Tests {

    TEST(WebGlHdrTextureTest, AHalfFloatTextureKeepsItsValuesAboveOneAndItsRowOrder) {
        WithWebGlBackend(GpuPass::kWidth, GpuPass::kHeight, [](WebGlRendererBackend& backend) { GpuEnvironment::ExpectAHdrTextureToKeepItsValuesAndDrawAsGiven(backend); });
    }

    TEST(WebGlHdrTextureTest, AnImageThatCannotBeATextureMakesNone) {
        WithWebGlBackend(GpuPass::kWidth, GpuPass::kHeight, [](WebGlRendererBackend& backend) { GpuEnvironment::ExpectABadHdrImageToBeRefused(backend); });
    }

}  // namespace BECore::Tests
