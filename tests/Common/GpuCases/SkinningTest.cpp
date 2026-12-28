#include <Common/GpuCases/GpuTestBackend.h>
#include <Common/GpuSkinningCases.h>

// Skinning: the pictures every GPU backend must give, however it brings the joint matrices to the vertex shader

namespace BECore::Tests {

    TEST(BE_GPU_SUITE(SkinningTest), SkinnedVerticesFollowTheirJoints) {
        GpuBackend::ForEach(GpuPass::kWidth, GpuPass::kHeight, [](IRenderer& backend) { GpuPass::ExpectSkinnedVerticesToFollowTheirJoints(backend); });
    }

    TEST(BE_GPU_SUITE(SkinningTest), InstancesOfOneDrawTakeTheirOwnJoints) {
        GpuBackend::ForEach(GpuPass::kWidth, GpuPass::kHeight, [](IRenderer& backend) { GpuPass::ExpectInstancesOfOneDrawToTakeTheirOwnJoints(backend); });
    }

    TEST(BE_GPU_SUITE(SkinningTest), EveryDrawReadsTheStorageBoundAtIt) {
        GpuBackend::ForEach(GpuPass::kWidth, GpuPass::kHeight, [](IRenderer& backend) { GpuPass::ExpectEveryDrawToReadTheStorageBoundAtIt(backend); });
    }

    TEST(BE_GPU_SUITE(SkinningTest), ASkinnedMeshCastsAndReceivesTheShadowOfItsPose) {
        GpuBackend::ForEach(GpuPass::kWidth, GpuPass::kHeight, [](IRenderer& backend) { GpuPass::ExpectASkinnedMeshToCastAndReceiveTheShadowOfItsPose(backend); });
    }

    TEST(BE_GPU_SUITE(SkinningTest), TheSampleModelIsDrawnInItsPose) {
        GpuBackend::ForEach(GpuPass::kWidth, GpuPass::kHeight, [](IRenderer& backend) { GpuPass::ExpectTheSampleModelToBeDrawnInItsPose(backend, GpuBackend::SampleModelFile()); });
    }

}  // namespace BECore::Tests
