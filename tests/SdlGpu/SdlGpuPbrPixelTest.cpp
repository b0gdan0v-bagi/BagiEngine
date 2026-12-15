#include <Common/GpuPbrCases.h>
#include <SdlGpu/SdlGpuTestSupport.h>

namespace BECore::Tests {

    namespace {

        void ForEachPbrBackend(FunctionRef<void(SdlGpuRendererBackend&)> body) {
            ForEachSdlGpuBackend(GpuPbr::kWidth, GpuPbr::kHeight, [&body](SdlGpuRendererBackend& backend, SdlGpuDriver) { body(backend); });
        }

    }  // namespace

    TEST(SdlGpuPbrPixelTest, AnEmissiveMaterialAddsItsColor) {
        ForEachPbrBackend([](SdlGpuRendererBackend& backend) { GpuPbr::ExpectAnEmissiveMaterialToAddItsColor(backend); });
    }

    TEST(SdlGpuPbrPixelTest, MetallicTakesTheDiffuseDownToTheAmbientTerm) {
        ForEachPbrBackend([](SdlGpuRendererBackend& backend) { GpuPbr::ExpectMetallicToTakeTheDiffuseDownToTheAmbientTerm(backend); });
    }

    TEST(SdlGpuPbrPixelTest, EachInstanceOfADrawTakesItsOwnFactors) {
        ForEachPbrBackend([](SdlGpuRendererBackend& backend) { GpuPbr::ExpectEachInstanceOfADrawToTakeItsOwnFactors(backend); });
    }

    TEST(SdlGpuPbrPixelTest, TheFactorsReachPlainSurfaceAndSkinnedInstances) {
        ForEachPbrBackend([](SdlGpuRendererBackend& backend) { GpuPbr::ExpectTheFactorsToReachPlainSurfaceAndSkinnedInstances(backend); });
    }

}  // namespace BECore::Tests
