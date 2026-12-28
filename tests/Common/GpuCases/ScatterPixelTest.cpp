#include <Common/GpuCases/GpuTestBackend.h>
#include <Common/GpuScatterCases.h>

namespace BECore::Tests {

    namespace {

        void ForEachScatterBackend(uint32_t width, uint32_t height, FunctionRef<void(IRenderer&)> body) {
            GpuBackend::ForEach(width, height, body);
        }

    }  // namespace

    TEST(BE_GPU_SUITE(ScatterPixelTest), GroupsAreDrawnFromTheirPartOfTheBufferAndThoseOutOfViewAreLeftOut) {
        ForEachScatterBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](IRenderer& backend) { GpuScatter::ExpectGroupsToBeDrawnFromTheirPartOfTheBufferAndThoseOutOfViewLeftOut(backend); });
    }

    TEST(BE_GPU_SUITE(ScatterPixelTest), AGroupShadowsTheFloorWithinTheShadowDistanceAlone) {
        ForEachScatterBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](IRenderer& backend) { GpuScatter::ExpectAGroupToShadowTheFloorWithinTheShadowDistanceAlone(backend); });
    }

    TEST(BE_GPU_SUITE(ScatterPixelTest), ALowerDensityLeavesWhatStaysAsItWasAndZeroDrawsNone) {
        ForEachScatterBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](IRenderer& backend) { GpuScatter::ExpectALowerDensityToLeaveWhatStaysAsItWasAndZeroToDrawNone(backend); });
    }

    TEST(BE_GPU_SUITE(ScatterPixelTest), GroupsShadowTheFloorWithCascadesFromAboveTheViewToo) {
        ForEachScatterBackend(GpuShadow::kSceneWidth, GpuShadow::kSceneHeight, [](IRenderer& backend) { GpuScatter::ExpectGroupsToShadowTheFloorWithCascades(backend); });
    }

}  // namespace BECore::Tests
