#include <Common/GpuCases/GpuTestBackend.h>
#include <Common/GpuInstancingCases.h>

// Instanced draws: the pictures every GPU backend must give

namespace BECore::Tests {

    TEST(BE_GPU_SUITE(InstancingTest), InstancedDrawsCountOneSubmissionAndKeepTheirBlocks) {
        GpuBackend::ForEach(GpuPass::kWidth, GpuPass::kHeight, [](IRenderer& backend) {
            GpuPass::ExpectInstancedDrawsToCountOneSubmissionAndKeepTheirBlocks(backend, GpuBackend::FramesInFlight(), [&backend] { return GpuBackend::FrameGeometryCapacity(backend); });
        });
    }

    TEST(BE_GPU_SUITE(InstancingTest), InstancesHaveTheirOwnPlaceTintAndPartOfTheAtlas) {
        GpuBackend::ForEach(GpuPass::kWidth, GpuPass::kHeight, [](IRenderer& backend) { GpuPass::ExpectInstancesToHaveTheirOwnPlaceTintAndPartOfTheAtlas(backend, GpuBackend::FramesInFlight()); });
    }

    TEST(BE_GPU_SUITE(InstancingTest), AnInstanceBufferDrawsFromAnyFirstInstanceInAnyFrame) {
        GpuBackend::ForEach(GpuPass::kWidth, GpuPass::kHeight, [](IRenderer& backend) { GpuPass::ExpectAnInstanceBufferToDrawFromAnyFirstInstanceInAnyFrame(backend, GpuBackend::FramesInFlight()); });
    }

    TEST(BE_GPU_SUITE(InstancingTest), AnInstancedDepthPassShadowsWhatTheSameBlockDraws) {
        GpuBackend::ForEach(GpuPass::kWidth, GpuPass::kHeight, [](IRenderer& backend) { GpuPass::ExpectAnInstancedDepthPassToShadowWhatTheSameBlockDraws(backend, GpuBackend::FramesInFlight()); });
    }

}  // namespace BECore::Tests
