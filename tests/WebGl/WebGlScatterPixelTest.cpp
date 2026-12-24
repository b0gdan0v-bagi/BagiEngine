#include <Common/GpuScatterCases.h>
#include <WebGl/WebGlTestSupport.h>

// Instance sets on the WebGL backend: the pictures of the other GPU backends

namespace BECore::Tests {

    TEST(WebGlScatterPixelTest, GroupsAreDrawnFromTheirPartOfTheBufferAndThoseOutOfViewAreLeftOut) {
        WithWebGlBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight,
                         [](WebGlRendererBackend& backend) { GpuScatter::ExpectGroupsToBeDrawnFromTheirPartOfTheBufferAndThoseOutOfViewLeftOut(backend); });
    }

    TEST(WebGlScatterPixelTest, AGroupShadowsTheFloorWithinTheShadowDistanceAlone) {
        WithWebGlBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](WebGlRendererBackend& backend) { GpuScatter::ExpectAGroupToShadowTheFloorWithinTheShadowDistanceAlone(backend); });
    }

    TEST(WebGlScatterPixelTest, ALowerDensityLeavesWhatStaysAsItWasAndZeroDrawsNone) {
        WithWebGlBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](WebGlRendererBackend& backend) { GpuScatter::ExpectALowerDensityToLeaveWhatStaysAsItWasAndZeroToDrawNone(backend); });
    }

    TEST(WebGlScatterPixelTest, GroupsShadowTheFloorWithCascadesFromAboveTheViewToo) {
        WithWebGlBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](WebGlRendererBackend& backend) { GpuScatter::ExpectGroupsToShadowTheFloorWithCascades(backend); });
    }

}  // namespace BECore::Tests
