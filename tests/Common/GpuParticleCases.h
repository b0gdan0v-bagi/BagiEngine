#pragma once

// The cases of the billboards of Renderer3D, which particles are drawn with, on a GPU backend. The tests of the GPU backends call them, so they
// expect the same pixels of each: every case takes a started backend with a back buffer of GpuParticle::kWidth x kHeight.

#include <BECore/Math/Color.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Renderer/ITexture.h>
#include <BECore/Renderer/Render3D/Mesh.h>
#include <BECore/Renderer/Render3D/Renderer3D.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <BECore/Renderer/Render3D/Scene3D.h>
#include <BECore/Types/Types.h>
#include <Common/FrameCapture.h>
#include <Common/GpuPassCases.h>
#include <Common/GpuQuads.h>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <gtest/gtest.h>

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

}  // namespace BECore::Tests::GpuParticle
