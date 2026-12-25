#include <Common/GpuTerrainCases.h>
#include <Vulkan/VulkanTestSupport.h>

namespace BECore::Tests {

    TEST(VulkanGpuTerrainPixelTest, AWeightMapMixesFourLayersLitAsTheEnginesSurfaces) {
        ForEachOffscreenBackend(GpuTerrain::kSide, GpuTerrain::kSide, [](VulkanRendererBackend& backend) { GpuTerrain::ExpectAWeightMapToMixFourLayersLitAsSurfaces(backend); });
    }

}  // namespace BECore::Tests
