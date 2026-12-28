#include <Common/Gpu2DMaterialCases.h>
#include <Common/GpuCases/GpuTestBackend.h>

// Sprite materials, a game's and the stock ones: the pictures every GPU backend must give

namespace BECore::Tests {

    TEST(BE_GPU_SUITE(SpriteMaterialTest), AGameSpriteMaterialDrawsSpritesWithItsShaderAndValues) {
        GpuBackend::ForEach(GpuPass::kWidth, GpuPass::kHeight, [](IRenderer& backend) {
            if (Optional<CompiledShader> cooked = GpuBackend::CookedShader(Gpu2DMaterial::kShader)) {
                CoreManager::GetShaderLibrary().Add(std::move(*cooked));
                Gpu2DMaterial::ExpectMaterialsOfGameSpriteToDrawSprites(backend);
            } else {
                Gpu2DMaterial::ExpectAGameSpriteMaterialToDraw(backend);
            }
        });
    }

    TEST(BE_GPU_SUITE(SpriteMaterialTest), TheStockSpriteMaterialsDrawWhatTheyAreNamedFor) {
        GpuBackend::ForEach(GpuPass::kWidth, GpuPass::kHeight, [](IRenderer& backend) { StockSpriteMaterial::ExpectTheStockSpriteMaterialsToDraw(backend); });
    }

}  // namespace BECore::Tests
