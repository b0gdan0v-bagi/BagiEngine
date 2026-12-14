#pragma once

// A game's sprite material: a sprite shader of its own content layer and a `.material.xml` of its values

#include <BECore/Renderer/Material/MaterialResource.h>
#include <BECore/Resource/ResourceManager.h>
#include <Common/GpuGameShaderCases.h>

namespace BECore::Tests::Gpu2DMaterial {

    inline constexpr StringView kShader = "GameSprite";

    inline constexpr StringView kDescriptor = R"(<Shader source="GameSprite.slang" vertexEntry="vsMain" fragmentEntry="fsMain">
  <parameters><item name="color" x="1" y="1" z="1" color="true"/></parameters>
</Shader>)";

    // What is drawn, tinted, times the `pattern` over the picture and the material's `color`. `showPictureUv` paints the place in the picture instead.
    // Of the per-sprite values, x flashes towards white and y shifts what is sampled to the right
    inline constexpr StringView kSource = R"(#include "Sprite2D.slangh"

struct DrawConstants {
    float4 color;
    float showPictureUv;
};

BAGI_DRAW_BLOCK ConstantBuffer<DrawConstants> draw;
BAGI_TEXTURE(1) Sampler2D pattern;

[shader("fragment")]
float4 fsMain(SpriteVertexOutput input) : SV_Target {
    const float2 place = SpritePictureUv(input);
    const float4 texel = SampleSpriteInside(input, input.uv + float2(input.values.y, 0.0));
    const float4 plain = texel * input.color * pattern.Sample(place) * draw.color;
    const float3 flashed = lerp(plain.rgb, float3(1.0), saturate(input.values.x));
    return float4(draw.showPictureUv != 0.0 ? float3(place, 0.0) : flashed, plain.a);
}
)";

    inline constexpr StringView kMaterial = R"(<Material shader="GameSprite">
  <parameters><item name="color" x="1" y="0.5" z="0.25"/></parameters>
</Material>)";

    /// The sprites of materials of `GameSprite` of the library on a backend with a back buffer of GpuPass::kWidth x kHeight: a parameter and a
    /// named texture reach the pixel, the per-sprite values differ inside one batch, a sprite of an atlas knows its own part and materials of one
    /// pass do not leak into each other or into plain draws
    inline void ExpectMaterialsOfGameSpriteToDrawSprites(IRenderer& backend) {
        ASSERT_TRUE(backend.CanDrawMaterials());
        const TestTempFolder folder("GpuSpriteMaterial");
        const String path = folder.Write("sprite.material.xml", String(kMaterial));
        ResourceManager& resources = CoreManager::GetResourceManager();
        {
            constexpr Color kWhite{255, 255, 255, 255};
            constexpr Color kRed{255, 0, 0, 255};
            constexpr Color kGreen{0, 255, 0, 255};
            constexpr Color kBlue{0, 0, 255, 255};
            constexpr Color kYellow{255, 255, 0, 255};
            constexpr uint32_t kAtlasWidth = 16;
            constexpr uint32_t kAtlasHeight = 8;
            Vector<Color> texels;
            for (uint32_t i = 0; i < kAtlasWidth * kAtlasHeight; ++i) {
                texels.push_back(i % kAtlasWidth < kAtlasWidth / 2 ? kRed : kGreen);
            }
            const IntrusivePtr<ITexture> atlas = backend.CreateTexture(reinterpret_cast<const uint8_t*>(texels.data()), kAtlasWidth, kAtlasHeight);
            const IntrusivePtr<ITexture> white = backend.CreateTexture(reinterpret_cast<const uint8_t*>(&kWhite), 1, 1);
            const Array<Color, 2> halves{kWhite, kBlue};
            ASSERT_TRUE(atlas && white);

            const IntrusivePtr<MaterialResource> orange = resources.Load<MaterialResource>(path.c_str()).GetPtr();
            ASSERT_TRUE(orange);
            orange->SetTexture("pattern"_intern, backend.CreateTexture(reinterpret_cast<const uint8_t*>(&kYellow), 1, 1));
            MaterialAsset asset;
            asset.shader = PoolString::Intern(kShader);
            MaterialParameter color;
            color.name = "color"_intern;
            color.y = 1.0f;
            asset.parameters.push_back(color);
            const IntrusivePtr<MaterialResource> green = MaterialResource::Create("green.material.xml"_intern, asset);
            asset.parameters.clear();
            const IntrusivePtr<MaterialResource> striped = MaterialResource::Create("striped.material.xml"_intern, asset);
            striped->SetTexture("pattern"_intern, backend.CreateTexture(reinterpret_cast<const uint8_t*>(halves.data()), 2, 1));

            const auto sprite = [&](MaterialResource& material, const Rect& rect, const Vec4& values) {
                const ScopedDrawMaterial scope(backend, &material, values);
                backend.DrawTexture(*white, nullptr, rect.x, rect.y, rect.w, rect.h);
            };
            const Color tinted{255, 128, 0, 255};  // the material's colour times the yellow texture
            const Color orangePlain{220, 120, 30, 255};

            (void)backend.TakeRenderCounters();
            const PixelBuffer first = CaptureFrame(backend, GpuPass::kBackground, [&] {
                sprite(*orange, Rect{4.0f, 4.0f, 16.0f, 16.0f}, {});
                sprite(*orange, Rect{24.0f, 4.0f, 16.0f, 16.0f}, Vec4{1.0f, 0.0f, 0.0f, 0.0f});
                sprite(*green, Rect{44.0f, 4.0f, 16.0f, 16.0f}, {});
                backend.DrawFilledRect(4.0f, 28.0f, 12.0f, 12.0f, orangePlain);
                sprite(*orange, Rect{24.0f, 28.0f, 16.0f, 16.0f}, {});
            });
            EXPECT_EQ(backend.TakeRenderCounters().drawCalls, 4u) << "the two sprites that differ in their values alone are one batch";
            ExpectPixel(first, 12, 12, tinted);
            ExpectPixel(first, 32, 12, kWhite);
            ExpectPixel(first, 52, 12, kGreen);
            ExpectPixel(first, 10, 34, orangePlain);
            ExpectPixel(first, 32, 36, tinted);
            ExpectPixel(first, 2, 2, GpuPass::kBackground);

            // The left half of the atlas: the pattern lies over that part alone, and a sample shifted into the neighbour shows nothing
            const Rect leftHalf{0.0f, 0.0f, static_cast<float>(kAtlasWidth) / 2.0f, static_cast<float>(kAtlasHeight)};
            EXPECT_TRUE(orange->SetParameter("color"_intern, {1.0f, 1.0f, 1.0f, 1.0f}));
            const PixelBuffer second = CaptureFrame(backend, GpuPass::kBackground, [&] {
                {
                    const ScopedDrawMaterial scope(backend, striped.Get());
                    backend.DrawTexture(*atlas, &leftHalf, 4.0f, 8.0f, 32.0f, 32.0f);
                }
                {
                    const ScopedDrawMaterial scope(backend, striped.Get(), Vec4{0.0f, 0.5f, 0.0f, 0.0f});
                    backend.DrawTexture(*atlas, &leftHalf, 40.0f, 4.0f, 16.0f, 16.0f);
                }
                sprite(*orange, Rect{40.0f, 28.0f, 16.0f, 16.0f}, {});
            });
            ExpectPixel(second, 8, 24, kRed);
            ExpectPixel(second, 32, 24, Color{0, 0, 0, 255});  // red times the pattern's blue
            ExpectPixel(second, 48, 12, GpuPass::kBackground);
            ExpectPixel(second, 48, 36, kYellow);  // a parameter changed since the frame before
        }
        resources.Evict(path.c_str());
    }

    /// The game's way: the shader is a descriptor and a source of a content layer of its own, compiled by the run
    inline void ExpectAGameSpriteMaterialToDraw(IRenderer& backend) {
        const GpuGameShader::GameShaderLayer layer(kShader, kDescriptor, kSource);
        ASSERT_TRUE(layer.mounted);
        ExpectMaterialsOfGameSpriteToDrawSprites(backend);
    }

}  // namespace BECore::Tests::Gpu2DMaterial
