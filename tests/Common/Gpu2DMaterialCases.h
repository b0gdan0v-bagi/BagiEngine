#pragma once

// Sprite materials drawn by every GPU backend: a game's, with a sprite shader of its own content layer and a `.material.xml` of its values,
// and those the engine ships

#include <BECore/Renderer/Material/MaterialResource.h>
#include <BECore/Resource/ResourceManager.h>
#include <Common/GpuGameShaderCases.h>
#include <Common/ScopedContentMount.h>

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
        const ScopedContentMount mount(folder.Root());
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

namespace BECore::Tests::StockSpriteMaterial {

    inline constexpr Array<StringView, 4> kNames{"SpriteFlash", "SpriteOutline", "SpriteDissolve", "SpriteGrayscale"};

    inline String PathOf(StringView name) {
        return Format("assets/materials/{}.material.xml", name);
    }

    /// A shipped material for one case: it leaves the resource cache with the object, and what the case wrote into it goes too
    class Loaded {
    public:
        explicit Loaded(StringView name) : _path(PathOf(name)), _material(CoreManager::GetResourceManager().Load<MaterialResource>(_path.c_str()).GetPtr()) {}

        ~Loaded() {
            CoreManager::GetResourceManager().Evict(_path.c_str());
        }

        Loaded(const Loaded&) = delete;
        Loaded& operator=(const Loaded&) = delete;

        [[nodiscard]] MaterialResource* Get() const {
            return _material.Get();
        }

    private:
        String _path;
        IntrusivePtr<MaterialResource> _material;
    };

    /// @p source of @p texture drawn over @p rect with @p material and the value @p x of the sprite
    inline void Draw(IRenderer& backend, const Loaded& material, ITexture& texture, const Rect& rect, float x = 0.0f, const Rect* source = nullptr) {
        const ScopedDrawMaterial scope(backend, material.Get(), Vec4{x, 0.0f, 0.0f, 0.0f});
        backend.DrawTexture(texture, source, rect.x, rect.y, rect.w, rect.h);
    }

    inline IntrusivePtr<ITexture> MakeSolid(IRenderer& backend, const Color& color) {
        return backend.CreateTexture(reinterpret_cast<const uint8_t*>(&color), 1, 1);
    }

    inline void ExpectFlashToPaintOverThePicture(IRenderer& backend) {
        const Loaded flash("SpriteFlash");
        const IntrusivePtr<ITexture> green = MakeSolid(backend, Color{0, 255, 0, 255});
        ASSERT_TRUE(flash.Get() && green);

        const PixelBuffer first = CaptureFrame(backend, GpuPass::kBackground, [&] {
            Draw(backend, flash, *green, Rect{4.0f, 4.0f, 16.0f, 16.0f});
            Draw(backend, flash, *green, Rect{24.0f, 4.0f, 16.0f, 16.0f}, 0.5f);
            Draw(backend, flash, *green, Rect{44.0f, 4.0f, 16.0f, 16.0f}, 1.0f);
        });
        ExpectPixel(first, 12, 12, Color{0, 255, 0, 255});
        ExpectPixel(first, 32, 12, Color{188, 255, 188, 255});  // half way to white in linear light
        ExpectPixel(first, 52, 12, Color{255, 255, 255, 255});

        EXPECT_TRUE(flash.Get()->SetParameter("color"_intern, {1.0f, 0.0f, 0.0f, 1.0f}));
        EXPECT_TRUE(flash.Get()->SetParameter("amount"_intern, {1.0f}));
        const PixelBuffer second = CaptureFrame(backend, GpuPass::kBackground, [&] { Draw(backend, flash, *green, Rect{4.0f, 4.0f, 16.0f, 16.0f}); });
        ExpectPixel(second, 12, 12, Color{255, 0, 0, 255});
    }

    inline void ExpectGrayscaleToDrainThePicture(IRenderer& backend) {
        const Loaded grayscale("SpriteGrayscale");
        const IntrusivePtr<ITexture> red = MakeSolid(backend, Color{255, 0, 0, 255});
        ASSERT_TRUE(grayscale.Get() && red);

        const PixelBuffer image = CaptureFrame(backend, GpuPass::kBackground, [&] {
            Draw(backend, grayscale, *red, Rect{4.0f, 4.0f, 16.0f, 16.0f});
            Draw(backend, grayscale, *red, Rect{24.0f, 4.0f, 16.0f, 16.0f}, -1.0f);
        });
        const uint8_t gray = GpuPass::Encode(0.2126f);  // how bright pure red is, in linear light
        ExpectPixel(image, 12, 12, Color{gray, gray, gray, 255});
        ExpectPixel(image, 32, 12, Color{255, 0, 0, 255});
    }

    /// The pixels of @p area that have @p color
    inline uint32_t CountPixels(const PixelBuffer& image, const Rect& area, const Color& color) {
        const Array<uint8_t, kPixelChannels> wanted{color.r, color.g, color.b, color.a};
        uint32_t count = 0;
        for (auto y = static_cast<uint32_t>(area.y); y < static_cast<uint32_t>(area.y + area.h); ++y) {
            for (auto x = static_cast<uint32_t>(area.x); x < static_cast<uint32_t>(area.x + area.w); ++x) {
                const size_t offset = (static_cast<size_t>(y) * image.width + x) * kPixelChannels;
                bool same = offset + kPixelChannels <= image.rgba.size();
                for (size_t channel = 0; same && channel < kPixelChannels; ++channel) {
                    same = std::abs(static_cast<int>(image.rgba[offset + channel]) - static_cast<int>(wanted[channel])) <= kPixelTolerance;
                }
                count += same ? 1 : 0;
            }
        }
        return count;
    }

    inline void ExpectDissolveToBurnThePictureAway(IRenderer& backend) {
        const Loaded dissolve("SpriteDissolve");
        const Color picture{0, 255, 0, 255};
        const IntrusivePtr<ITexture> green = MakeSolid(backend, picture);
        ASSERT_TRUE(dissolve.Get() && green);

        const Rect area{8.0f, 8.0f, 32.0f, 32.0f};
        const auto all = static_cast<uint32_t>(area.w * area.h);
        const Color edge{255, 128, 26, 255};  // the shipped `edgeColor`
        const auto drawn = [&](float x) { return CaptureFrame(backend, GpuPass::kBackground, [&] { Draw(backend, dissolve, *green, area, x); }); };

        EXPECT_EQ(CountPixels(drawn(0.0f), area, picture), all) << "nothing is gone or lit at 0";
        const PixelBuffer half = drawn(0.5f);
        EXPECT_GT(CountPixels(half, area, picture), 0u);
        EXPECT_GT(CountPixels(half, area, edge), 0u);
        EXPECT_GT(CountPixels(half, area, GpuPass::kBackground), 0u);
        EXPECT_EQ(CountPixels(drawn(1.0f), area, GpuPass::kBackground), all) << "nothing is left at 1";
    }

    inline void ExpectOutlineToRimTheOpaqueTexelsInsideThePictureOnly(IRenderer& backend) {
        const Loaded outline("SpriteOutline");
        // The left half is the sprite's: transparent but for a square in its middle. The right half is an opaque neighbour of an atlas
        constexpr uint32_t kSide = 16;
        constexpr uint32_t kFirstOpaque = 6;
        constexpr uint32_t kPastOpaque = 10;
        const Color body{0, 255, 0, 255};
        Vector<Color> texels;
        for (uint32_t row = 0; row < kSide; ++row) {
            for (uint32_t column = 0; column < 2 * kSide; ++column) {
                const bool inside = column >= kFirstOpaque && column < kPastOpaque && row >= kFirstOpaque && row < kPastOpaque;
                texels.push_back(column >= kSide ? Color{255, 0, 0, 255} : inside ? body : Color{0, 0, 0, 0});
            }
        }
        const IntrusivePtr<ITexture> atlas = backend.CreateTexture(reinterpret_cast<const uint8_t*>(texels.data()), 2 * kSide, kSide);
        ASSERT_TRUE(outline.Get() && atlas);

        const Rect leftHalf{0.0f, 0.0f, static_cast<float>(kSide), static_cast<float>(kSide)};
        const Rect area{8.0f, 8.0f, 32.0f, 32.0f};  // two pixels a texel
        const PixelBuffer image = CaptureFrame(backend, GpuPass::kBackground, [&] { Draw(backend, outline, *atlas, area, 0.0f, &leftHalf); });
        ExpectPixel(image, 24, 24, body);
        ExpectPixel(image, 18, 24, Color{255, 255, 255, 255});
        ExpectPixel(image, 12, 12, GpuPass::kBackground);
        ExpectPixel(image, 38, 24, GpuPass::kBackground);  // the neighbour is within the line's width of it, and is not looked at

        // The sprite takes the width of the line away
        const PixelBuffer bare = CaptureFrame(backend, GpuPass::kBackground, [&] { Draw(backend, outline, *atlas, area, -2.0f, &leftHalf); });
        ExpectPixel(bare, 24, 24, body);
        ExpectPixel(bare, 18, 24, GpuPass::kBackground);
    }

    /// Each shipped sprite material draws what its name says, on a backend with a back buffer of GpuPass::kWidth x kHeight
    inline void ExpectTheStockSpriteMaterialsToDraw(IRenderer& backend) {
        EngineEnvironment::EnsureCoreServices();
        {
            SCOPED_TRACE("SpriteFlash");
            ExpectFlashToPaintOverThePicture(backend);
        }
        {
            SCOPED_TRACE("SpriteGrayscale");
            ExpectGrayscaleToDrainThePicture(backend);
        }
        {
            SCOPED_TRACE("SpriteDissolve");
            ExpectDissolveToBurnThePictureAway(backend);
        }
        {
            SCOPED_TRACE("SpriteOutline");
            ExpectOutlineToRimTheOpaqueTexelsInsideThePictureOnly(backend);
        }
    }

}  // namespace BECore::Tests::StockSpriteMaterial
