#include <Common/GpuSkinningCases.h>
#include <SdlGpu/SdlGpuTestSupport.h>

namespace BECore::Tests {

    TEST(SdlGpuSkinningTest, SkinnedVerticesFollowTheirJoints) {
        ForEachSdlGpuBackend(GpuPass::kWidth, GpuPass::kHeight, [](SdlGpuRendererBackend& backend, SdlGpuDriver) { GpuPass::ExpectSkinnedVerticesToFollowTheirJoints(backend); });
    }

    TEST(SdlGpuSkinningTest, InstancesOfOneDrawTakeTheirOwnJoints) {
        ForEachSdlGpuBackend(GpuPass::kWidth, GpuPass::kHeight, [](SdlGpuRendererBackend& backend, SdlGpuDriver) { GpuPass::ExpectInstancesOfOneDrawToTakeTheirOwnJoints(backend); });
    }

    TEST(SdlGpuSkinningTest, EveryDrawReadsTheStorageBoundAtIt) {
        ForEachSdlGpuBackend(GpuPass::kWidth, GpuPass::kHeight, [](SdlGpuRendererBackend& backend, SdlGpuDriver) { GpuPass::ExpectEveryDrawToReadTheStorageBoundAtIt(backend); });
    }

    TEST(SdlGpuSkinningTest, ASkinnedMeshCastsAndReceivesTheShadowOfItsPose) {
        ForEachSdlGpuBackend(GpuPass::kWidth, GpuPass::kHeight, [](SdlGpuRendererBackend& backend, SdlGpuDriver) { GpuPass::ExpectASkinnedMeshToCastAndReceiveTheShadowOfItsPose(backend); });
    }

}  // namespace BECore::Tests
