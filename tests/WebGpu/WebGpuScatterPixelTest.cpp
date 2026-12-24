#include <Common/GpuScatterCases.h>
#include <WebGpu/WebGpuTestSupport.h>

// Instance sets on the WebGPU backend: the pictures of the other GPU backends

namespace BECore::Tests {

    TEST(WebGpuScatterPixelTest, GroupsAreDrawnFromTheirPartOfTheBufferAndThoseOutOfViewAreLeftOut) {
        WithWebGpuBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight,
                          [](WebGpuRendererBackend& backend) { GpuScatter::ExpectGroupsToBeDrawnFromTheirPartOfTheBufferAndThoseOutOfViewLeftOut(backend); });
    }

    TEST(WebGpuScatterPixelTest, AGroupShadowsTheFloorWithinTheShadowDistanceAlone) {
        WithWebGpuBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](WebGpuRendererBackend& backend) { GpuScatter::ExpectAGroupToShadowTheFloorWithinTheShadowDistanceAlone(backend); });
    }

    TEST(WebGpuScatterPixelTest, ALowerDensityLeavesWhatStaysAsItWasAndZeroDrawsNone) {
        WithWebGpuBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](WebGpuRendererBackend& backend) { GpuScatter::ExpectALowerDensityToLeaveWhatStaysAsItWasAndZeroToDrawNone(backend); });
    }

    TEST(WebGpuScatterPixelTest, GroupsShadowTheFloorWithCascadesFromAboveTheViewToo) {
        WithWebGpuBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](WebGpuRendererBackend& backend) { GpuScatter::ExpectGroupsToShadowTheFloorWithCascades(backend); });
    }

}  // namespace BECore::Tests
