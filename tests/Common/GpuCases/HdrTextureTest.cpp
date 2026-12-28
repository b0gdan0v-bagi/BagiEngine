#include <Common/GpuCases/GpuTestBackend.h>
#include <Common/GpuEnvironmentCases.h>

namespace BECore::Tests {

    TEST(BE_GPU_SUITE(HdrTextureTest), AHalfFloatTextureKeepsItsValuesAboveOneAndItsRowOrder) {
        GpuBackend::ForEach(GpuPass::kWidth, GpuPass::kHeight, [](IRenderer& backend) { GpuEnvironment::ExpectAHdrTextureToKeepItsValuesAndDrawAsGiven(backend); });
    }

    TEST(BE_GPU_SUITE(HdrTextureTest), AnImageThatCannotBeATextureMakesNone) {
        GpuBackend::ForEach(GpuPass::kWidth, GpuPass::kHeight, [](IRenderer& backend) { GpuEnvironment::ExpectABadHdrImageToBeRefused(backend); });
    }

}  // namespace BECore::Tests
