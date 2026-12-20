#pragma once

// The cases of the billboards of Renderer3D, which particles are drawn with, on a GPU backend. The tests of the GPU backends call them, so they
// expect the same pixels of each: every case takes a started backend with a back buffer of GpuParticle::kWidth x kHeight.

#include <BECore/Math/Color.h>
#include <BECore/Renderer/HdrImage.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Renderer/ITexture.h>
#include <BECore/Renderer/Render3D/EnvironmentShading.h>
#include <BECore/Renderer/Render3D/Mesh.h>
#include <BECore/Renderer/Render3D/Renderer3D.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <BECore/Renderer/Render3D/Scene3D.h>
#include <BECore/Types/Types.h>
#include <Common/FrameCapture.h>
#include <Common/GpuPassCases.h>
#include <Common/GpuQuads.h>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <gtest/gtest.h>
#include <numbers>

namespace BECore::Tests::GpuParticle {

    using GpuPass::Encode;
    using GpuPass::kBackground;

    inline constexpr uint32_t kWidth = 128;
    inline constexpr uint32_t kHeight = 96;
    inline constexpr float kByte = 255.0f;

    /// The default camera over kBackground, and meshes under a white ambient light alone
    struct Stage {
        explicit Stage(IRenderer& renderer) : backend(renderer) {
            scene.light.intensity = 0.0f;
            scene.ambient.intensity = 1.0f;
        }

        PixelBuffer Capture() {
            return CaptureFrame(backend, kBackground, [&] {
                PassDesc pass;
                pass.clearColor = kBackground;
                const std::expected<void, String> drawn = renderer3D.Render(backend, scene, pass);
                EXPECT_TRUE(drawn.has_value()) << (drawn ? "" : drawn.error().c_str());
            });
        }

        /// The pixel that shows the point @p world
        [[nodiscard]] Array<uint32_t, 2> PixelOf(const Vec3& world) const {
            const Vec4 clip = Renderer3D::ViewProjection(scene.camera, static_cast<float>(kWidth) / kHeight) * Vec4{world, 1.0f};
            return {static_cast<uint32_t>((0.5f + 0.5f * clip.x / clip.w) * kWidth), static_cast<uint32_t>((0.5f - 0.5f * clip.y / clip.w) * kHeight)};
        }

        void Expect(const PixelBuffer& image, const Vec3& world, const Color& expected) const {
            const auto [x, y] = PixelOf(world);
            SCOPED_TRACE(::testing::Message() << "at (" << world.x << ", " << world.y << ", " << world.z << ")");
            ExpectPixel(image, x, y, expected);
        }

        /// The linear light of the pixel of @p image that shows @p world
        [[nodiscard]] Vec3 LightAt(const PixelBuffer& image, const Vec3& world) const {
            const auto [x, y] = PixelOf(world);
            const size_t offset = (static_cast<size_t>(y) * image.width + x) * kPixelChannels;
            if (offset + kPixelChannels > image.rgba.size()) {
                ADD_FAILURE() << "no pixel (" << x << ", " << y << ")";
                return {};
            }
            return ColorToLinear(Color{image.rgba[offset], image.rgba[offset + 1], image.rgba[offset + 2], image.rgba[offset + 3]}).XYZ();
        }

        IRenderer& backend;
        Renderer3D renderer3D;
        Scene3D scene;
    };

    inline Vec3 Linear(const Color& color) {
        return ColorToLinear(color).XYZ();
    }

    inline float Alpha(const Color& color) {
        return static_cast<float>(color.a) / kByte;
    }

    /// @p color over @p below in linear light, by its alpha
    inline Vec3 Over(const Color& color, const Vec3& below) {
        return Linear(color) * Alpha(color) + below * (1.0f - Alpha(color));
    }

    inline Color Shown(const Vec3& light) {
        return {Encode(light.x), Encode(light.y), Encode(light.z), 255};
    }

    /**
     * A billboard is a quad of its size about its place, its sRGB colour blended by its alpha in linear light. Its texture stands upright
     * (row 0 at the top), and a rotation turns it clockwise on the screen.
     */
    inline void ExpectABillboardToBlendItsColourOverTheBackgroundAndToStandUpright(IRenderer& backend) {
        constexpr Color kSmoke{220, 120, 30, 128};
        constexpr Color kWhite{255, 255, 255, 255};
        constexpr Color kRed{255, 0, 0, 255};
        constexpr Color kGreen{0, 255, 0, 255};
        constexpr Color kBlue{0, 0, 255, 255};
        // A colour to a block of 2 x 2 texels, so that the middle of a quarter of the quad samples one colour alone
        constexpr uint32_t kSide = 4;
        Vector<uint8_t> pixels;
        for (uint32_t y = 0; y < kSide; ++y) {
            for (uint32_t x = 0; x < kSide; ++x) {
                const Color texel = y < kSide / 2 ? (x < kSide / 2 ? kRed : kGreen) : (x < kSide / 2 ? kBlue : kWhite);
                pixels.insert(pixels.end(), {texel.r, texel.g, texel.b, texel.a});
            }
        }
        const IntrusivePtr<ITexture> quarters = backend.CreateTexture(pixels.data(), kSide, kSide);
        ASSERT_TRUE(quarters);

        const Array<Billboard, 1> plain{Billboard{.position = Vec3{-2.0f, 1.0f, 0.0f}, .size = Vec2{1.6f, 0.8f}, .color = kSmoke}};
        const Array<Billboard, 2> pictures{Billboard{.position = Vec3{1.5f, 0.0f, 0.0f}, .size = Vec2{2.0f, 2.0f}},
                                           Billboard{.position = Vec3{-1.5f, -1.5f, 0.0f}, .size = Vec2{1.6f, 1.6f}, .rotation = 90.0f}};
        Stage stage(backend);
        stage.scene.billboardGroups.push_back(BillboardGroup{{plain.data(), plain.size()}});
        stage.scene.billboardGroups.push_back(BillboardGroup{{pictures.data(), pictures.size()}, quarters.Get()});
        const PixelBuffer image = stage.Capture();

        const Color blended = Shown(Over(kSmoke, Linear(kBackground)));
        stage.Expect(image, Vec3{-2.0f, 1.0f, 0.0f}, blended);
        stage.Expect(image, Vec3{-1.35f, 1.0f, 0.0f}, blended);
        stage.Expect(image, Vec3{-2.0f, 1.65f, 0.0f}, kBackground);

        stage.Expect(image, Vec3{1.0f, 0.5f, 0.0f}, kRed);
        stage.Expect(image, Vec3{2.0f, 0.5f, 0.0f}, kGreen);
        stage.Expect(image, Vec3{1.0f, -0.5f, 0.0f}, kBlue);
        stage.Expect(image, Vec3{2.0f, -0.5f, 0.0f}, kWhite);

        // Turned a quarter clockwise, the bottom left is at the top left
        stage.Expect(image, Vec3{-1.9f, -1.1f, 0.0f}, kBlue);
        stage.Expect(image, Vec3{-1.1f, -1.1f, 0.0f}, kRed);
        stage.Expect(image, Vec3{-1.1f, -1.9f, 0.0f}, kGreen);
        stage.Expect(image, Vec3{-1.9f, -1.9f, 0.0f}, kWhite);
    }

    /// An opaque mesh hides what is behind it and not what is in front, and an additive billboard adds its light to the picture
    inline void ExpectAnOpaqueMeshToHideTheBillboardsBehindItAndAddToAddLight(IRenderer& backend) {
        constexpr Color kBehind{20, 200, 60, 255};
        constexpr Color kInFront{240, 220, 20, 255};
        constexpr Color kGlow{100, 60, 20, 128};
        IGpuDevice* const device = backend.GetGpuDevice();
        ASSERT_TRUE(device);
        const IntrusivePtr<Mesh> cube = Mesh::Create(*device, MakeUnitCube());
        ASSERT_TRUE(cube);
        Stage stage(backend);
        stage.scene.instances.push_back(MeshInstance{cube.Get(), Material{{}, Color{120, 120, 120, 255}}, Mat4::Scale(Vec3{1.6f, 1.6f, 1.6f})});
        const PixelBuffer alone = stage.Capture();

        const Array<Billboard, 1> behind{Billboard{.position = Vec3{0.0f, 0.0f, -2.0f}, .size = Vec2{5.0f, 3.0f}, .color = kBehind}};
        const Array<Billboard, 1> front{Billboard{.position = Vec3{0.0f, 0.4f, 2.0f}, .size = Vec2{0.4f, 0.4f}, .color = kInFront}};
        const Array<Billboard, 1> glow{Billboard{.position = Vec3{-2.5f, 1.7f, 0.0f}, .size = Vec2{0.8f, 0.8f}, .color = kGlow}};
        stage.scene.billboardGroups.push_back(BillboardGroup{{behind.data(), behind.size()}});
        stage.scene.billboardGroups.push_back(BillboardGroup{{front.data(), front.size()}});
        stage.scene.billboardGroups.push_back(BillboardGroup{{glow.data(), glow.size()}, nullptr, BlendMode::Add});
        const PixelBuffer image = stage.Capture();

        stage.Expect(image, Vec3{0.0f, -0.4f, 0.8f}, Shown(stage.LightAt(alone, Vec3{0.0f, -0.4f, 0.8f})));
        stage.Expect(image, Vec3{1.8f, 0.0f, -2.0f}, kBehind);
        stage.Expect(image, Vec3{0.0f, 0.4f, 2.0f}, kInFront);
        stage.Expect(image, Vec3{-2.5f, 1.7f, 0.0f}, Shown(Linear(kBackground) + Linear(kGlow) * Alpha(kGlow)));
    }

    /// A billboard behind a translucent mesh shows through it, and one in front covers it by its own alpha
    inline void ExpectABillboardToShowThroughATranslucentMeshAndToCoverItFromTheFront(IRenderer& backend) {
        constexpr Color kGlass{200, 50, 50, 128};
        constexpr Color kBehind{20, 200, 60, 255};
        constexpr Color kInFront{240, 220, 20, 128};
        IGpuDevice* const device = backend.GetGpuDevice();
        ASSERT_TRUE(device);
        const IntrusivePtr<Mesh> pane = Mesh::Create(*device, QuadData(-2.4f, -0.8f, 2.4f, 0.8f, 0.0f));
        ASSERT_TRUE(pane);
        Stage stage(backend);
        stage.scene.instances.push_back(MeshInstance{pane.Get(), Material{{}, kGlass}, Mat4::Identity()});
        const PixelBuffer alone = stage.Capture();

        const Array<Billboard, 2> billboards{Billboard{.position = Vec3{-1.5f, 0.0f, -1.0f}, .size = Vec2{0.8f, 0.8f}, .color = kBehind},
                                             Billboard{.position = Vec3{1.2f, 0.0f, 1.0f}, .size = Vec2{0.6f, 0.6f}, .color = kInFront}};
        stage.scene.billboardGroups.push_back(BillboardGroup{{billboards.data(), billboards.size()}});
        const PixelBuffer image = stage.Capture();

        const Vec3 behind = billboards[0].position;
        const Vec3 front = billboards[1].position;
        // The pane blends over what is there: the billboard in place of the background adds what the two differ by, as far as the pane lets through
        const Vec3 through = stage.LightAt(alone, behind) + (Linear(kBehind) - Linear(kBackground)) * (1.0f - Alpha(kGlass));
        stage.Expect(image, behind, Shown(through));
        stage.Expect(image, front, Shown(Over(kInFront, stage.LightAt(alone, front))));
        stage.Expect(image, Vec3{}, Shown(stage.LightAt(alone, Vec3{})));
    }

    /// A lit billboard takes the sun around a normal toward the camera (from the side still a third), the lamps in reach and the sky, else the
    /// flat ambient; an unlit one shows its colour. A scene of billboards alone has its lamps chosen too
    inline void ExpectALitBillboardToTakeTheLightOfTheSceneAndAnUnlitOneNot(IRenderer& backend) {
        constexpr Color kAlbedo{200, 200, 200, 255};
        constexpr Color kSun{255, 0, 0, 255};
        constexpr Color kLamp{0, 0, 255, 255};
        constexpr float kSunIntensity = 1.2f;
        // A sun at a right angle to the normal, with a wrap of a half: (0 + 0.5) / (1 + 0.5)
        constexpr float kSunFromTheSide = 1.0f / 3.0f;
        constexpr float kLampIntensity = 0.8f;
        constexpr float kLampRange = 1.5f;
        constexpr float kAmbient = 0.2f;
        const Vec3 above{0.0f, 1.2f, 0.0f};
        const Vec3 below{0.0f, -1.2f, 0.0f};
        const Vec3 unlitPlace{1.0f, -1.2f, 0.0f};  // within the lamp's range

        const Array<Billboard, 2> lit{Billboard{.position = above, .size = Vec2{0.6f, 0.6f}, .color = kAlbedo}, Billboard{.position = below, .size = Vec2{0.6f, 0.6f}, .color = kAlbedo}};
        const Array<Billboard, 1> unlit{Billboard{.position = unlitPlace, .size = Vec2{0.6f, 0.6f}, .color = kAlbedo}};
        Stage stage(backend);
        stage.scene.ambient.intensity = kAmbient;
        stage.scene.light.direction = Vec3{-1.0f, 0.0f, 0.0f};
        stage.scene.light.color = kSun;
        stage.scene.light.intensity = kSunIntensity;
        const LocalLight lamp{.position = below + Vec3{0.0f, 0.0f, 1.0f}, .color = kLamp, .intensity = kLampIntensity, .range = kLampRange};
        stage.scene.localLights.push_back(lamp);
        stage.scene.billboardGroups.push_back(BillboardGroup{{lit.data(), lit.size()}, nullptr, BlendMode::Alpha, true});
        stage.scene.billboardGroups.push_back(BillboardGroup{{unlit.data(), unlit.size()}});
        const PixelBuffer image = stage.Capture();

        const Vec3 fromSky = Vec3{kAmbient, kAmbient, kAmbient} + Linear(kSun) * (kSunIntensity * kSunFromTheSide);
        const Vec3 fromLamp = Linear(kLamp) * (kLampIntensity * LocalLightFalloff((lamp.position - below).LengthSquared(), 1.0f / (kLampRange * kLampRange)));
        const Vec3 albedo = Linear(kAlbedo);
        stage.Expect(image, above, Shown(Vec3{albedo.x * fromSky.x, albedo.y * fromSky.y, albedo.z * fromSky.z}));
        stage.Expect(image, below, Shown(Vec3{albedo.x * (fromSky.x + fromLamp.x), albedo.y * (fromSky.y + fromLamp.y), albedo.z * (fromSky.z + fromLamp.z)}));
        stage.Expect(image, unlitPlace, kAlbedo);

        // A sky in place of the ambient, turned a quarter, so that its x coefficient lights the side that faces the camera
        constexpr float kSkyIntensity = 1.5f;
        const float yaw = std::numbers::pi_v<float> * 0.5f;
        const Array<uint16_t, 4> black{};
        Environment3D sky;
        sky.specular = backend.CreateHdrTexture({1, 1, 1, black});
        ASSERT_TRUE(sky.specular);
        sky.irradiance[0] = Vec3{0.5f, 0.5f, 0.5f};
        sky.irradiance[1] = Vec3{0.0f, 0.8f, 0.0f};
        sky.irradiance[3] = Vec3{-0.6f, 0.0f, 0.0f};
        sky.intensity = kSkyIntensity;
        sky.yawRadians = yaw;
        sky.showSky = false;
        stage.scene.environment = sky;
        stage.scene.light.intensity = 0.0f;
        stage.scene.localLights.clear();
        const PixelBuffer underTheSky = stage.Capture();

        for (const Vec3& centre : {above, below}) {
            const Vec3 normal = (stage.scene.camera.position - centre).Normalized();
            const Vec3 light = EnvironmentIrradiance(sky.irradiance, RotateAboutY(normal, std::cos(yaw), -std::sin(yaw))) * kSkyIntensity;
            stage.Expect(underTheSky, centre, Shown(Vec3{albedo.x * light.x, albedo.y * light.y, albedo.z * light.z}));
        }
        stage.Expect(underTheSky, unlitPlace, kAlbedo);
    }

    /// In the fog a billboard of `Alpha` goes toward the fog's colour, and one of `Add` or `Multiply` toward changing nothing
    inline void ExpectBillboardsToFadeIntoTheFogByTheirBlendModes(IRenderer& backend) {
        constexpr Color kSmoke{220, 120, 30, 160};
        constexpr Color kFog{40, 90, 200, 255};
        constexpr float kDensity = 0.2f;
        const Array<Billboard, 1> mixed{Billboard{.position = Vec3{-2.0f, 0.0f, 0.0f}, .size = Vec2{0.8f, 0.8f}, .color = kSmoke}};
        const Array<Billboard, 1> added{Billboard{.position = Vec3{0.0f, 0.0f, 0.0f}, .size = Vec2{0.8f, 0.8f}, .color = kSmoke}};
        const Array<Billboard, 1> multiplied{Billboard{.position = Vec3{2.0f, 0.0f, 0.0f}, .size = Vec2{0.8f, 0.8f}, .color = kSmoke}};
        Stage stage(backend);
        stage.scene.fog = Fog3D{.color = kFog, .density = kDensity};
        stage.scene.billboardGroups.push_back(BillboardGroup{{mixed.data(), mixed.size()}});
        stage.scene.billboardGroups.push_back(BillboardGroup{{added.data(), added.size()}, nullptr, BlendMode::Add});
        stage.scene.billboardGroups.push_back(BillboardGroup{{multiplied.data(), multiplied.size()}, nullptr, BlendMode::Multiply});
        const PixelBuffer image = stage.Capture();

        const auto through = [&](const Billboard& billboard) { return std::exp(-kDensity * (billboard.position - stage.scene.camera.position).Length()); };
        const Vec3 background = Linear(kBackground);
        const Vec3 smoke = Linear(kSmoke);
        const Vec3 fog = Linear(kFog);
        const float alpha = Alpha(kSmoke);
        stage.Expect(image, mixed[0].position, Shown((fog + (smoke - fog) * through(mixed[0])) * alpha + background * (1.0f - alpha)));
        stage.Expect(image, added[0].position, Shown(background + smoke * (alpha * through(added[0]))));
        const Vec3 source = smoke * through(multiplied[0]);
        const float coverage = alpha * through(multiplied[0]);
        stage.Expect(image, multiplied[0].position, Shown(Vec3{source.x * background.x, source.y * background.y, source.z * background.z} + background * (1.0f - coverage)));
    }

}  // namespace BECore::Tests::GpuParticle
