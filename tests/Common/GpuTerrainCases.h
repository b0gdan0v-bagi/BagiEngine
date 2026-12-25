#pragma once

// The picture of the stock material family `Terrain` on a GPU backend: the tests of the backends call it. A layer of the ground has to show the
// same pixels as the engine's own lit surface of that colour and roughness, under the same light, so the case takes no number of the lighting.

#include <BECore/Math/Mat4.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Renderer/Material/MaterialResource.h>
#include <BECore/Renderer/Render3D/MeshData.h>
#include <BECore/Renderer/Render3D/Renderer3D.h>
#include <BECore/Renderer/Render3D/Scene3D.h>
#include <BECore/Types/Types.h>
#include <Common/FrameCapture.h>
#include <Common/GpuEnvironmentCases.h>
#include <cmath>
#include <cstdint>
#include <gtest/gtest.h>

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

    inline IntrusivePtr<MaterialResource> MakeGroundMaterial(IRenderer& backend) {
        MaterialAsset asset;
        asset.shader = "Terrain"_intern;
        const auto set = [&asset](PoolString name, float x, float y, float z, float w) {
            MaterialParameter parameter;
            parameter.name = name;
            parameter.x = x;
            parameter.y = y;
            parameter.z = z;
            parameter.w = w;
            asset.parameters.push_back(parameter);
        };
        set("repeats"_intern, 2.0f, 1.0f, 1.0f, 1.0f);
        set("tint1"_intern, 128.0f / 255.0f, 1.0f, 1.0f, 1.0f);
        set("roughness"_intern, kLooks[0].roughness, kLooks[3].roughness, kLooks[4].roughness, kLooks[5].roughness);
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
            constexpr float kCasterHeight = 2.0f;
            scene.instances.clear();
            scene.instances.push_back(MeshInstance{ground.Get(), surface, Mat4::Identity()});
            scene.instances.push_back(MeshInstance{caster.Get(), Material{}, Mat4::Translation({0.9f, kCasterHeight, -2.0f})});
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

}  // namespace BECore::Tests::GpuTerrain
