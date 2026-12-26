#include <Common/GpuScatterCases.h>
#include <SdlGpu/SdlGpuTestSupport.h>

namespace BECore::Tests {

    namespace {

        void ForEachScatterBackend(uint32_t width, uint32_t height, FunctionRef<void(SdlGpuRendererBackend&)> body) {
            ForEachSdlGpuBackend(width, height, [&body](SdlGpuRendererBackend& backend, SdlGpuDriver) { body(backend); });
        }

    }  // namespace

    TEST(SdlGpuScatterPixelTest, GroupsAreDrawnFromTheirPartOfTheBufferAndThoseOutOfViewAreLeftOut) {
        ForEachScatterBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight,
                              [](SdlGpuRendererBackend& backend) { GpuScatter::ExpectGroupsToBeDrawnFromTheirPartOfTheBufferAndThoseOutOfViewLeftOut(backend); });
    }

    TEST(SdlGpuScatterPixelTest, AGroupShadowsTheFloorWithinTheShadowDistanceAlone) {
        ForEachScatterBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](SdlGpuRendererBackend& backend) { GpuScatter::ExpectAGroupToShadowTheFloorWithinTheShadowDistanceAlone(backend); });
    }

    TEST(SdlGpuScatterPixelTest, ALowerDensityLeavesWhatStaysAsItWasAndZeroDrawsNone) {
        ForEachScatterBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight,
                              [](SdlGpuRendererBackend& backend) { GpuScatter::ExpectALowerDensityToLeaveWhatStaysAsItWasAndZeroToDrawNone(backend); });
    }

    TEST(SdlGpuScatterPixelTest, GroupsShadowTheFloorWithCascadesFromAboveTheViewToo) {
        ForEachScatterBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](SdlGpuRendererBackend& backend) { GpuScatter::ExpectGroupsToShadowTheFloorWithCascades(backend); });
    }

}  // namespace BECore::Tests
