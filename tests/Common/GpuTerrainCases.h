#pragma once

// The picture of the stock material family `Terrain` on a GPU backend: the tests of the backends call it. A layer of the ground has to show the
// same pixels as the engine's own lit surface of that colour and roughness, under the same light, so the case takes no number of the lighting.

#include <BECore/Math/Mat4.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Renderer/Material/MaterialResource.h>
#include <BECore/Renderer/Render3D/MeshData.h>
#include <BECore/Renderer/Render3D/Renderer3D.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <BECore/Renderer/Render3D/Scene3D.h>
#include <BECore/Terrain/TerrainGeometry.h>
#include <BECore/Terrain/TerrainStrips.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <Common/FrameCapture.h>
#include <Common/GpuEnvironmentCases.h>
#include <Common/Require.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <gtest/gtest.h>
#include <numbers>

namespace BECore::Tests::GpuTerrain {

    inline constexpr uint32_t kSide = 128;
    inline constexpr float kHalf = 4.0f;  // of the ground, which fills the picture
    inline constexpr float kEyeHeight = 10.0f;
    inline const Color kBackground{40, 90, 200, 255};

    /// A place of the picture, which is the ground from above: (0, 0) is its corner at -X and -Z, so a pixel is kSide times the UV
    struct Spot {
        uint32_t x;
        uint32_t y;
    };

    /// What a layer shows at its spot: the texel there, the layer's tint and roughness
    struct Look {
        Spot spot;
        Color texel;
        Color tint;
        float roughness;
    };

    inline const Color kFirstTexel{220, 60, 40, 255};
    inline const Color kSecondTexel{230, 200, 50, 255};
    inline const Color kWhiteTint{255, 255, 255, 255};

    // The first layer is a pattern of two colours that repeats twice over the tile, so both halves of its quarter show one each. The second spot
    // of it is where the caster's shadow falls
    inline const Array<Look, 6> kLooks{Look{{16, 32}, kFirstTexel, kWhiteTint, 1.0f},
                                       Look{{44, 44}, kSecondTexel, kWhiteTint, 1.0f},
                                       Look{{44, 32}, kSecondTexel, kWhiteTint, 1.0f},
                                       Look{{96, 32}, Color{40, 180, 60, 255}, Color{128, 255, 255, 255}, 0.4f},
                                       Look{{32, 96}, Color{50, 90, 210, 255}, kWhiteTint, 0.7f},
                                       Look{{96, 96}, Color{200, 200, 200, 255}, kWhiteTint, 0.25f}};
    inline constexpr size_t kShadowedLook = 2;

    inline IntrusivePtr<ITexture> MakeTexel(IRenderer& backend, const Color& color) {
        const Array<uint8_t, kPixelChannels> texel{color.r, color.g, color.b, color.a};
        return backend.CreateTexture(texel.data(), 1, 1);
    }

    inline void SetParameter(MaterialAsset& asset, PoolString name, float x, float y, float z, float w) {
        MaterialParameter parameter;
        parameter.name = name;
        parameter.x = x;
        parameter.y = y;
        parameter.z = z;
        parameter.w = w;
        asset.parameters.push_back(parameter);
    }

    inline IntrusivePtr<MaterialResource> MakeGroundMaterial(IRenderer& backend) {
        MaterialAsset asset;
        asset.shader = "Terrain"_intern;
        SetParameter(asset, "repeats"_intern, 2.0f, 1.0f, 1.0f, 1.0f);
        SetParameter(asset, "tint1"_intern, 128.0f / 255.0f, 1.0f, 1.0f, 1.0f);
        SetParameter(asset, "roughness"_intern, kLooks[0].roughness, kLooks[3].roughness, kLooks[4].roughness, kLooks[5].roughness);
        const IntrusivePtr<MaterialResource> material = MaterialResource::Create("terrain.material.xml"_intern, std::move(asset));

        // A quarter for each layer: none, red, green, blue
        constexpr uint32_t kMapSide = 4;
        Vector<uint8_t> weights;
        for (uint32_t y = 0; y < kMapSide; ++y) {
            for (uint32_t x = 0; x < kMapSide; ++x) {
                const bool right = x >= kMapSide / 2;
                const bool lower = y >= kMapSide / 2;
                weights.push_back(right && !lower ? 255 : 0);
                weights.push_back(lower && !right ? 255 : 0);
                weights.push_back(lower && right ? 255 : 0);
                weights.push_back(255);
            }
        }
        material->SetTexture("weightMap"_intern, backend.CreateTexture(weights.data(), kMapSide, kMapSide));
        Vector<uint8_t> pattern;
        for (const Color& color : {kFirstTexel, kFirstTexel, kSecondTexel, kSecondTexel}) {
            pattern.insert(pattern.end(), {color.r, color.g, color.b, color.a});
        }
        material->SetTexture("layer0"_intern, backend.CreateTexture(pattern.data(), 4, 1), {TextureWrap::Repeat, TextureWrap::Repeat});
        material->SetTexture("layer1"_intern, MakeTexel(backend, kLooks[3].texel));
        material->SetTexture("layer2"_intern, MakeTexel(backend, kLooks[4].texel));
        material->SetTexture("layer3"_intern, MakeTexel(backend, kLooks[5].texel));
        return material;
    }

    inline Color ColorAt(const PixelBuffer& image, const Spot& spot) {
        const size_t offset = (size_t{spot.y} * image.width + spot.x) * kPixelChannels;
        if (offset + kPixelChannels > image.rgba.size()) {
            ADD_FAILURE() << "no pixel (" << spot.x << ", " << spot.y << ")";
            return {};
        }
        return {image.rgba[offset], image.rgba[offset + 1], image.rgba[offset + 2], image.rgba[offset + 3]};
    }

    inline bool DiffersClearly(const Color& a, const Color& b) {
        return std::abs(a.r - b.r) + std::abs(a.g - b.g) + std::abs(a.b - b.b) > 3 * kPixelTolerance;
    }

    /// The ground seen from straight above, with a small plane over it that throws its shadow onto the second quarter of the first layer
    struct Stage {
        explicit Stage(IRenderer& renderer) : backend(renderer) {
            IGpuDevice& device = *renderer.GetGpuDevice();
            ground = Mesh::Create(device, MakePlane({2.0f * kHalf, 2.0f * kHalf}));
            caster = Mesh::Create(device, MakePlane({1.0f, 1.0f}));
            scene.camera.position = {0.0f, kEyeHeight, 0.0f};
            scene.camera.target = {};
            scene.camera.up = {0.0f, 0.0f, -1.0f};
            scene.camera.fovYRadians = 2.0f * std::atan(kHalf / kEyeHeight);
            scene.camera.nearPlane = 1.0f;
            scene.camera.farPlane = 2.0f * kEyeHeight;
            scene.light.direction = {-1.0f, -1.0f, 0.0f};  // the shadow of a point lies as far toward -X as it is high
        }

        void CastShadows() {
            DirectionalShadow shadow;
            shadow.radius = 2.0f * kHalf;
            scene.light.shadow = shadow;
        }

        PixelBuffer Capture(const Material& surface) {
            scene.instances.clear();
            scene.instances.push_back(MeshInstance{ground.Get(), surface, Mat4::Identity()});
            scene.instances.push_back(MeshInstance{caster.Get(), Material{}, Mat4::Translation(casterPosition)});
            return CaptureScene();
        }

        /// The picture of the scene as it stands
        PixelBuffer CaptureScene() {
            PassDesc pass;
            pass.colorLoadOp = PassLoadOp::Load;
            return CaptureFrame(backend, kBackground, [&] {
                const std::expected<void, String> rendered = renderer3D.Render(backend, scene, pass);
                EXPECT_TRUE(rendered.has_value()) << (rendered ? "" : rendered.error().c_str());
            });
        }

        IRenderer& backend;
        Renderer3D renderer3D;
        Scene3D scene;
        IntrusivePtr<Mesh> ground;
        IntrusivePtr<Mesh> caster;
        Vec3 casterPosition{0.9f, 2.0f, -2.0f};
    };

    /// Every spot of the terrain shows what the lit surface of its colour shows there; the terrain's picture is returned
    inline PixelBuffer ExpectTheLayersToBeLitAsSurfaces(Stage& stage, const Material& terrain) {
        const PixelBuffer image = stage.Capture(terrain);
        for (const Look& look : kLooks) {
            Material surface;
            surface.texture = MakeTexel(stage.backend, look.texel);
            surface.tint = look.tint;
            surface.roughness = look.roughness;
            const PixelBuffer expected = stage.Capture(surface);
            ExpectPixel(image, look.spot.x, look.spot.y, ColorAt(expected, look.spot));
        }
        return image;
    }

    /// The four regions of a weight map show the four layers, in the light, in a shadow, in a fog and under an environment
    inline void ExpectAWeightMapToMixFourLayersLitAsSurfaces(IRenderer& backend) {
        ASSERT_NE(backend.GetGpuDevice(), nullptr);
        Stage stage(backend);
        const IntrusivePtr<MaterialResource> material = MakeGroundMaterial(backend);
        Material terrain;
        material->Apply(terrain);
        const Spot shadowed = kLooks[kShadowedLook].spot;

        const PixelBuffer lit = ExpectTheLayersToBeLitAsSurfaces(stage, terrain);
        EXPECT_TRUE(DiffersClearly(ColorAt(lit, kLooks[0].spot), ColorAt(lit, kLooks[1].spot))) << "the layer repeats";

        stage.CastShadows();
        const PixelBuffer inShadow = ExpectTheLayersToBeLitAsSurfaces(stage, terrain);
        EXPECT_TRUE(DiffersClearly(ColorAt(inShadow, shadowed), ColorAt(lit, shadowed)));

        stage.scene.fog.color = {200, 210, 230, 255};
        stage.scene.fog.density = 0.05f;
        const PixelBuffer fogged = ExpectTheLayersToBeLitAsSurfaces(stage, terrain);
        EXPECT_TRUE(DiffersClearly(ColorAt(fogged, shadowed), ColorAt(inShadow, shadowed)));

        const GpuEnvironment::Sky sky(backend);
        stage.scene.environment = sky.Describe(1.0f);
        const PixelBuffer underTheSky = ExpectTheLayersToBeLitAsSurfaces(stage, terrain);
        EXPECT_TRUE(DiffersClearly(ColorAt(underTheSky, shadowed), ColorAt(fogged, shadowed)));
    }

    /**
     * @brief The skirt under a lit edge is lit as without shadows, and the one under a shadowed edge is shadowed
     *
     * The camera looks at the near side of flat ground from below its level, so the skirt there fills the middle of the picture alone; a bed cut into
     * the middle of the tile makes it deep enough to see. The sun stands behind the far side: the ground hides every point below it from the sun.
     */
    inline void ExpectASkirtToTakeTheShadowOfTheEdgeAboveIt(IRenderer& backend) {
        ASSERT_NE(backend.GetGpuDevice(), nullptr);
        constexpr uint32_t kSamples = 17;
        constexpr float kBedDepth = 3.0f;
        const Spot underLitEdge{32, kSide / 2};
        const Spot underShadowedEdge{96, kSide / 2};

        TerrainStrip bed;
        bed.points = {{-kHalf, 0.0f, 0.0f}, {kHalf, 0.0f, 0.0f}};
        bed.width = 1.0f;
        bed.depth = kBedDepth;
        bed.shoulder = 0.0f;
        const HeightField flat = Require(HeightField::FromSamples(Vector<float>(size_t{kSamples} * kSamples, 0.0f), kSamples, {2.0f * kHalf, 2.0f * kHalf}));
        const HeightField field = CarveTerrainStrips(flat, {&bed, 1});

        Stage stage(backend);
        stage.ground = Mesh::Create(*backend.GetGpuDevice(), MakeTerrainChunk(field, MakeTerrainChunkGrid(field, kSamples - 1), 0, 0, 0));
        stage.scene.camera.position = {0.0f, -kBedDepth * 0.5f, kHalf + kEyeHeight};
        stage.scene.camera.target = {0.0f, -kBedDepth * 0.5f, kHalf};
        stage.scene.camera.up = {0.0f, 1.0f, 0.0f};
        stage.scene.light.direction = {0.0f, -1.0f, 1.0f};
        // Over the near edge toward the sun, above the second spot
        stage.casterPosition = {2.0f, 1.0f, kHalf - 1.0f};

        const IntrusivePtr<MaterialResource> material = MakeGroundMaterial(backend);
        Material terrain;
        material->Apply(terrain);
        // The layered family and the engine's own lit surface are two builds of the vertex stage
        for (const Material& surface : {terrain, Material{}}) {
            stage.scene.light.shadow = {};
            const PixelBuffer unshadowed = stage.Capture(surface);
            stage.CastShadows();
            const PixelBuffer shadowed = stage.Capture(surface);

            EXPECT_TRUE(DiffersClearly(ColorAt(unshadowed, underLitEdge), kBackground)) << "no skirt in the picture";
            ExpectPixel(shadowed, underLitEdge.x, underLitEdge.y, ColorAt(unshadowed, underLitEdge));
            EXPECT_TRUE(DiffersClearly(ColorAt(shadowed, underShadowedEdge), ColorAt(unshadowed, underShadowedEdge)));
        }
    }

    /// One layer over the whole ground. A vector parameter of the family has a component per layer, and only that of @p layer is written here
    struct GroundLayer {
        uint32_t layer = 0;
        float repeats = 1.0f;
        float detile = 0.0f;  // metres
        float variation = 0.0f;
    };

    inline IntrusivePtr<MaterialResource> MakeOneLayerMaterial(IRenderer& backend, const IntrusivePtr<ITexture>& picture, const GroundLayer& ground) {
        const Array<PoolString, 4> layerNames{"layer0"_intern, "layer1"_intern, "layer2"_intern, "layer3"_intern};
        MaterialAsset asset;
        asset.shader = "Terrain"_intern;
        const auto ofLayer = [&asset, &ground](PoolString name, float value) {
            Array<float, 4> components{};
            components[ground.layer] = value;
            SetParameter(asset, name, components[0], components[1], components[2], components[3]);
        };
        ofLayer("repeats"_intern, ground.repeats);
        ofLayer("detile"_intern, ground.detile);
        ofLayer("variation"_intern, ground.variation);
        const IntrusivePtr<MaterialResource> material = MaterialResource::Create("terrain.material.xml"_intern, std::move(asset));

        // Red, green and blue name the layers past the first
        Array<uint8_t, kPixelChannels> weights{0, 0, 0, 255};
        if (ground.layer > 0) {
            weights[ground.layer - 1] = 255;
        }
        material->SetTexture("weightMap"_intern, backend.CreateTexture(weights.data(), 1, 1));
        material->SetTexture(layerNames[ground.layer], picture, {TextureWrap::Repeat, TextureWrap::Repeat});
        return material;
    }

    /// A square picture of @p side texels, the colour of each from @p texel
    inline IntrusivePtr<ITexture> MakePicture(IRenderer& backend, uint32_t side, FunctionRef<Color(uint32_t, uint32_t)> texel) {
        Vector<uint8_t> pixels;
        for (uint32_t y = 0; y < side; ++y) {
            for (uint32_t x = 0; x < side; ++x) {
                const Color color = texel(x, y);
                pixels.insert(pixels.end(), {color.r, color.g, color.b, color.a});
            }
        }
        return backend.CreateTexture(pixels.data(), side, side);
    }

    /// Sixteen colours, so that no mirror and no shift of the picture is the picture
    inline IntrusivePtr<ITexture> MakeAsymmetricPicture(IRenderer& backend) {
        return MakePicture(backend, 4,
                           [](uint32_t x, uint32_t y) { return Color{static_cast<uint8_t>(30 + 60 * x), static_cast<uint8_t>(30 + 60 * y), static_cast<uint8_t>((x + y) % 2 != 0 ? 200 : 60), 255}; });
    }

    /// The ground of @p side metres across, which fills the picture seen from straight above
    inline void LookDownOnGround(Stage& stage, float side) {
        const float scale = side / (2.0f * kHalf);
        stage.ground = Mesh::Create(*stage.backend.GetGpuDevice(), MakePlane({side, side}));
        stage.scene.camera.position = {0.0f, kEyeHeight * scale, 0.0f};
        stage.scene.camera.nearPlane = scale;
        stage.scene.camera.farPlane = 2.0f * kEyeHeight * scale;
    }

    /// The ground alone, with no caster over it
    inline PixelBuffer CaptureGround(Stage& stage, const IntrusivePtr<MaterialResource>& material) {
        Material terrain;
        material->Apply(terrain);
        stage.scene.instances.clear();
        stage.scene.instances.push_back(MeshInstance{stage.ground.Get(), terrain, Mat4::Identity()});
        return stage.CaptureScene();
    }

    /// Four tiles of half the side that cover what the one tile of CaptureGround() covers
    inline PixelBuffer CaptureFourTiles(Stage& stage, const IntrusivePtr<MaterialResource>& material) {
        const IntrusivePtr<Mesh> tile = Mesh::Create(*stage.backend.GetGpuDevice(), MakePlane({kHalf, kHalf}));
        Material terrain;
        material->Apply(terrain);
        stage.scene.instances.clear();
        for (const float x : {-0.5f * kHalf, 0.5f * kHalf}) {
            for (const float z : {-0.5f * kHalf, 0.5f * kHalf}) {
                stage.scene.instances.push_back(MeshInstance{tile.Get(), terrain, Mat4::Translation({x, 0.0f, z})});
            }
        }
        return stage.CaptureScene();
    }

    /// The pixels of @p image that differ clearly from the pixel of @p other that lies (@p right, @p down) further
    inline uint32_t CountClearDifferences(const PixelBuffer& image, const PixelBuffer& other, uint32_t right = 0, uint32_t down = 0) {
        uint32_t count = 0;
        for (uint32_t y = 0; y + down < kSide; ++y) {
            for (uint32_t x = 0; x + right < kSide; ++x) {
                if (DiffersClearly(ColorAt(image, {x, y}), ColorAt(other, {x + right, y + down}))) {
                    ++count;
                }
            }
        }
        return count;
    }

    /// The largest difference of a channel between two neighbouring pixels
    inline int LargestStep(const PixelBuffer& image) {
        const auto step = [](const Color& a, const Color& b) { return std::max({std::abs(a.r - b.r), std::abs(a.g - b.g), std::abs(a.b - b.b)}); };
        int largest = 0;
        for (uint32_t y = 0; y + 1 < kSide; ++y) {
            for (uint32_t x = 0; x + 1 < kSide; ++x) {
                const Color here = ColorAt(image, {x, y});
                largest = std::max({largest, step(here, ColorAt(image, {x + 1, y})), step(here, ColorAt(image, {x, y + 1}))});
            }
        }
        return largest;
    }

    inline constexpr uint32_t kPixels = kSide * kSide;

    /// A layer that repeats over the ground repeats no more with a detiling cell, whichever of the four layers it is
    inline void ExpectADetiledLayerNotToRepeat(IRenderer& backend, bool full) {
        ASSERT_NE(backend.GetGpuDevice(), nullptr);
        Stage stage(backend);
        stage.scene.fullTerrainDetiling = full;
        LookDownOnGround(stage, 2.0f * kHalf);
        const IntrusivePtr<ITexture> picture = MakeAsymmetricPicture(backend);
        constexpr float kRepeats = 8.0f;
        constexpr uint32_t kPeriod = kSide / 8;  // of one repeat, in pixels
        for (uint32_t layer = 0; layer < 4; ++layer) {
            SCOPED_TRACE(::testing::Message() << "layer " << layer);
            const PixelBuffer plain = CaptureGround(stage, MakeOneLayerMaterial(backend, picture, {.layer = layer, .repeats = kRepeats}));
            EXPECT_EQ(CountClearDifferences(plain, plain, kPeriod, 0), 0u);
            EXPECT_EQ(CountClearDifferences(plain, plain, 0, kPeriod), 0u);
            const PixelBuffer detiled = CaptureGround(stage, MakeOneLayerMaterial(backend, picture, {.layer = layer, .repeats = kRepeats, .detile = 1.5f}));
            EXPECT_GT(CountClearDifferences(detiled, detiled, kPeriod, 0), kPixels / 3);
            EXPECT_GT(CountClearDifferences(detiled, detiled, 0, kPeriod), kPixels / 3);
        }
    }

    /// The scene's choice of the form reaches the shader: the cheaper one is another picture of the same ground
    inline void ExpectTheCheaperDetilingToBeAnotherPicture(IRenderer& backend) {
        ASSERT_NE(backend.GetGpuDevice(), nullptr);
        Stage stage(backend);
        LookDownOnGround(stage, 2.0f * kHalf);
        const IntrusivePtr<MaterialResource> material = MakeOneLayerMaterial(backend, MakeAsymmetricPicture(backend), {.repeats = 4.0f, .detile = 1.5f});
        const PixelBuffer full = CaptureGround(stage, material);
        stage.scene.fullTerrainDetiling = false;
        EXPECT_GT(CountClearDifferences(CaptureGround(stage, material), full), kPixels / 3);
    }

    /// The weights of the three reads of a pixel add up to one: a layer of one colour has no cells to show
    inline void ExpectADetiledLayerOfOneColourToBeDrawnAsWithout(IRenderer& backend) {
        ASSERT_NE(backend.GetGpuDevice(), nullptr);
        Stage stage(backend);
        LookDownOnGround(stage, 2.0f * kHalf);
        const IntrusivePtr<ITexture> picture = MakeTexel(backend, {150, 110, 70, 255});
        const PixelBuffer plain = CaptureGround(stage, MakeOneLayerMaterial(backend, picture, {.repeats = 4.0f}));
        EXPECT_TRUE(DiffersClearly(ColorAt(plain, {kSide / 2, kSide / 2}), kBackground)) << "no ground in the picture";
        const PixelBuffer detiled = CaptureGround(stage, MakeOneLayerMaterial(backend, picture, {.repeats = 4.0f, .detile = 1.0f}));
        EXPECT_EQ(CountClearDifferences(detiled, plain), 0u);
    }

    /// Where the lattice passes from one read to another the picture stays as smooth as its texture: no edge of a cell
    inline void ExpectADetiledLayerToHaveNoSeamBetweenItsCells(IRenderer& backend, bool full) {
        ASSERT_NE(backend.GetGpuDevice(), nullptr);
        Stage stage(backend);
        stage.scene.fullTerrainDetiling = full;
        LookDownOnGround(stage, 2.0f * kHalf);
        constexpr uint32_t kTexels = 16;
        const IntrusivePtr<ITexture> waves = MakePicture(backend, kTexels, [](uint32_t x, uint32_t y) {
            const auto wave = [](uint32_t texel) { return static_cast<uint8_t>(140.0f + 60.0f * std::sin(2.0f * std::numbers::pi_v<float> * static_cast<float>(texel) / kTexels)); };
            return Color{wave(x), wave(y), 140, 255};
        });
        constexpr float kRepeats = 8.0f;  // a texel a pixel
        const PixelBuffer plain = CaptureGround(stage, MakeOneLayerMaterial(backend, waves, {.repeats = kRepeats}));
        const PixelBuffer detiled = CaptureGround(stage, MakeOneLayerMaterial(backend, waves, {.repeats = kRepeats, .detile = 4.0f}));
        EXPECT_GT(CountClearDifferences(detiled, plain), kPixels / 3) << "the layer is not detiled";
        // The blend of two reads adds its own slope to that of the waves; a seam would add the difference of the reads at once
        EXPECT_LE(LargestStep(detiled), LargestStep(plain) * 2);
    }

    /// The lattice and the noise lie in the world, and a whole number of repeats to a tile: tiles side by side are one ground
    inline void ExpectADetiledGroundToHaveNoSeamBetweenTiles(IRenderer& backend, bool full) {
        ASSERT_NE(backend.GetGpuDevice(), nullptr);
        Stage stage(backend);
        stage.scene.fullTerrainDetiling = full;
        LookDownOnGround(stage, 2.0f * kHalf);
        const IntrusivePtr<ITexture> picture = MakeAsymmetricPicture(backend);
        const GroundLayer ofTheWhole{.repeats = 4.0f, .detile = 1.5f, .variation = 0.5f};
        GroundLayer ofATile = ofTheWhole;
        ofATile.repeats = 2.0f;
        const PixelBuffer whole = CaptureGround(stage, MakeOneLayerMaterial(backend, picture, ofTheWhole));
        const PixelBuffer tiles = CaptureFourTiles(stage, MakeOneLayerMaterial(backend, picture, ofATile));
        EXPECT_EQ(CountClearDifferences(tiles, whole), 0u);
        const PixelBuffer plain = CaptureGround(stage, MakeOneLayerMaterial(backend, picture, {.repeats = 4.0f}));
        EXPECT_GT(CountClearDifferences(whole, plain), kPixels / 3) << "the layer is not detiled";
    }

    /// A detiled layer is read from the mip its repeats ask for: far more texels than pixels give their mean, not some of them
    inline void ExpectADetiledLayerToReadItsMips(IRenderer& backend) {
        ASSERT_NE(backend.GetGpuDevice(), nullptr);
        Stage stage(backend);
        LookDownOnGround(stage, 2.0f * kHalf);
        constexpr uint32_t kTexels = 16;
        const IntrusivePtr<ITexture> checks = MakePicture(backend, kTexels, [](uint32_t x, uint32_t y) {
            const uint8_t value = (x < kTexels / 2) != (y < kTexels / 2) ? 255 : 0;
            return Color{value, value, value, 255};
        });
        constexpr float kRepeats = 256.0f;  // two to a pixel
        const PixelBuffer plain = CaptureGround(stage, MakeOneLayerMaterial(backend, checks, {.repeats = kRepeats}));
        const PixelBuffer detiled = CaptureGround(stage, MakeOneLayerMaterial(backend, checks, {.repeats = kRepeats, .detile = 1.0f}));
        EXPECT_TRUE(DiffersClearly(ColorAt(plain, {kSide / 2, kSide / 2}), kBackground)) << "no ground in the picture";
        EXPECT_EQ(CountClearDifferences(detiled, plain), 0u);
    }

    /// The variation makes the ground of one colour lighter and darker from place to place, by no more than its strength
    inline void ExpectVariationToChangeTheBrightnessWithinItsBound(IRenderer& backend) {
        ASSERT_NE(backend.GetGpuDevice(), nullptr);
        Stage stage(backend);
        LookDownOnGround(stage, 256.0f);  // many cells of the noise
        constexpr uint8_t kGrey = 180;
        constexpr float kStrength = 0.5f;
        const auto capture = [&](float share, float variation) {
            const uint8_t value = LinearToSrgb(SrgbToLinear(kGrey) * share);
            return CaptureGround(stage, MakeOneLayerMaterial(backend, MakeTexel(backend, {value, value, value, 255}), {.variation = variation}));
        };
        const PixelBuffer darkest = capture(1.0f - kStrength, 0.0f);
        const PixelBuffer brightest = capture(1.0f + kStrength, 0.0f);
        const PixelBuffer varied = capture(1.0f, kStrength);
        uint32_t outside = 0;
        int low = 255;
        int high = 0;
        for (uint32_t y = 0; y < kSide; ++y) {
            for (uint32_t x = 0; x < kSide; ++x) {
                const int red = ColorAt(varied, {x, y}).r;
                if (red < ColorAt(darkest, {x, y}).r - kPixelTolerance || red > ColorAt(brightest, {x, y}).r + kPixelTolerance) {
                    ++outside;
                }
                low = std::min(low, red);
                high = std::max(high, red);
            }
        }
        EXPECT_EQ(outside, 0u);
        const int range = ColorAt(brightest, {kSide / 2, kSide / 2}).r - ColorAt(darkest, {kSide / 2, kSide / 2}).r;
        EXPECT_GT(range, 0);
        EXPECT_GT(high - low, range / 2);
    }

}  // namespace BECore::Tests::GpuTerrain
