#include <Common/GpuCases/GpuTestBackend.h>
#include <Common/GpuMaterialCases.h>

// A material of a game's shader: the picture every GPU backend must give

namespace BECore::Tests {

    TEST(BE_GPU_SUITE(MaterialTest), AGameMaterialDrawsWithItsShaderAndValues) {
        GpuBackend::ForEach(GpuPass::kWidth, GpuPass::kHeight, [](IRenderer& backend) {
            if (Optional<CompiledShader> cooked = GpuBackend::CookedShader(GpuMaterial::kShader)) {
                CoreManager::GetShaderLibrary().Add(std::move(*cooked));
                GpuMaterial::ExpectAMaterialOfGameFlatToDraw(backend);
            } else {
                GpuMaterial::ExpectAGameMaterialToDraw(backend);
            }
        });
    }

}  // namespace BECore::Tests
