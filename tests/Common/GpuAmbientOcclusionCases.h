#pragma once

// The ambient occlusion of Renderer3D on pixels. The tests of the GPU backends call these cases, so they expect the same pixels of each; every
// case takes a started backend with a back buffer of kWidth x kHeight. A picture with the effect is judged against the same scene without it:
// a point's drop is how much darker its green channel got. No scene is symmetric under either mirror, so an occlusion read with its rows or
// columns turned lands where the case expects none.

#include <BECore/Math/Mat4.h>
#include <BECore/Renderer/Render3D/Renderer3D.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <BECore/Renderer/Render3D/Scene3D.h>
#include <Common/GpuEnvironmentCases.h>
#include <Common/GpuLdrCases.h>
#include <Common/GpuQuads.h>
#include <Common/GpuShadowCases.h>
#include <algorithm>
#include <cstdint>
#include <gtest/gtest.h>

namespace BECore::Tests::GpuAmbientOcclusion {

    using GpuLdr::ColorAt;
    using GpuLdr::Differences;
    using GpuLdr::Distance;
    using GpuLdr::ExpectSamePicture;
    using GpuLdr::Spot;

    inline constexpr uint32_t kWidth = 256;
    inline constexpr uint32_t kHeight = 192;
    inline constexpr float kAmbient = 0.6f;
    inline constexpr float kRadius = 0.5f;
    // Levels of 255 that a contact loses at least at full strength under the flat ambient light
    inline constexpr int kContactDrop = 8;
    inline const Color kRed{255, 40, 40, 255};

    inline constexpr float kFloorSide = 40.0f;
    inline constexpr float kFloorThickness = 0.2f;
    // A box that stands on the floor, left of the middle of the picture
    inline constexpr float kBoxHalf = 0.5f;
    inline const Vec3 kBox{-1.0f, kBoxHalf, -0.5f};
    // On the floor, a tenth of a unit from the right face and from the front face of the box
    inline const Vec3 kRightFoot{-0.4f, 0.0f, -0.5f};
    inline const Vec3 kFrontFoot{-1.0f, 0.0f, 0.1f};

    /// A floor under the flat ambient light alone, seen from above by a Renderer3D the case keeps across its pictures
    struct Stage {
        explicit Stage(IRenderer& backend) {
            if (IGpuDevice* device = backend.GetGpuDevice()) {
                cube = Mesh::Create(*device, MakeUnitCube(), "cube"_intern);
                quad = Mesh::Create(*device, QuadData(-1.0f, -1.0f, 1.0f, 1.0f, 0.0f), "quad"_intern);
            }
            EXPECT_TRUE(cube && quad);
            scene.camera.position = Vec3{2.5f, 4.0f, 4.5f};
            scene.camera.target = Vec3{};
            scene.camera.fovYRadians = 0.8f;
            scene.light.direction = Vec3{-1.0f, -1.0f, -0.5f};
            scene.light.intensity = 0.0f;
            scene.ambient.intensity = kAmbient;
            AddBox(Vec3{0.0f, -0.5f * kFloorThickness, 0.0f}, Vec3{kFloorSide, kFloorThickness, kFloorSide});
        }

        void AddBox(const Vec3& center, const Vec3& size, const Material& material = {}) {
            scene.instances.push_back(MeshInstance{cube.Get(), material, Mat4::Translation(center) * Mat4::Scale(size)});
        }

        void AddTheBox(const Material& material = {}) {
            AddBox(kBox, Vec3{2.0f * kBoxHalf, 2.0f * kBoxHalf, 2.0f * kBoxHalf}, material);
        }

        /// A wall along x whose face at z = -2 meets the floor in a line that the camera of LookAtTheWall() shows level
        void AddTheWall() {
            AddBox(Vec3{0.0f, 2.0f, -2.25f}, Vec3{kFloorSide, 4.0f, 0.5f});
        }

        void LookAtTheWall() {
            scene.camera.position = Vec3{0.0f, 2.5f, 4.0f};
            scene.camera.target = Vec3{0.0f, 0.5f, -2.0f};
        }

        /// A quad that faces +Z
        void AddQuad(const Vec3& center, const Vec2& half, const Material& material) {
            scene.instances.push_back(MeshInstance{quad.Get(), material, Mat4::Translation(center) * Mat4::Scale(Vec3{half.x, half.y, 1.0f})});
        }

        struct Frame {
            PixelBuffer image;
            size_t problems = 0;  ///< the errors and warnings the frame logged: an occlusion the device could not make is one warning
        };

        /// One frame into the back buffer, or into @p target, read back
        Frame Capture(IRenderer& backend, float strength, AmbientOcclusionQuality quality = AmbientOcclusionQuality::Medium, const IntrusivePtr<IRenderTarget>& target = {}) {
            scene.ambientOcclusion.strength = strength;
            scene.ambientOcclusion.quality = quality;
            const LogRecorder log;
            const auto render = [&] {
                PassDesc pass;
                pass.target = target.Get();
                pass.colorLoadOp = target ? PassLoadOp::Clear : PassLoadOp::Load;
                pass.clearColor = GpuHdr::kBackground;
                const std::expected<void, String> drawn = renderer3D.Render(backend, scene, pass);
                EXPECT_TRUE(drawn.has_value()) << drawn.error().c_str();
            };
            Frame frame;
            if (target) {
                Optional<CaptureResult> taken;
                backend.BeginFrame(GpuHdr::kBackground);
                render();
                backend.RequestTargetCapture(target, [&taken](CaptureResult result) { taken = std::move(result); });
                backend.Present();
                backend.WaitIdle();
                if (taken && taken->has_value()) {
                    frame.image = std::move(taken->value());
                } else {
                    ADD_FAILURE() << "the target was not read back";
                    backend.RequestTargetCapture(target, [](CaptureResult) {});  // the callback must not outlive `taken`
                }
            } else {
                frame.image = CaptureFrame(backend, GpuHdr::kBackground, render);
            }
            LogEvent::Flush();
            frame.problems = log.Count(LogLevel::Error, {}) + log.Count(LogLevel::Warning, {});
            return frame;
        }

        /// The pixel that shows @p point in a picture of @p width x @p height
        [[nodiscard]] Spot At(const Vec3& point, uint32_t width = kWidth, uint32_t height = kHeight) const {
            const Vec2 uv = ShadowMapUv(Renderer3D::ViewProjection(scene.camera, static_cast<float>(width) / static_cast<float>(height)).TransformPoint(point));
            return {static_cast<uint32_t>(uv.x * static_cast<float>(width)), static_cast<uint32_t>(uv.y * static_cast<float>(height))};
        }

        Scene3D scene;
        IntrusivePtr<Mesh> cube;
        IntrusivePtr<Mesh> quad;
        Renderer3D renderer3D;
    };

    /// One scene without the effect and with it
    struct Pair {
        Pair(IRenderer& backend, Stage& stage, float strength = 1.0f, AmbientOcclusionQuality quality = AmbientOcclusionQuality::Medium) {
            Stage::Frame plain = stage.Capture(backend, 0.0f, quality);
            Stage::Frame occluded = stage.Capture(backend, strength, quality);
            EXPECT_EQ(plain.problems + occluded.problems, 0u);
            off = std::move(plain.image);
            on = std::move(occluded.image);
        }

        [[nodiscard]] int Drop(const Spot& at) const {
            return ColorAt(off, at)[1] - ColorAt(on, at)[1];
        }

        PixelBuffer off;
        PixelBuffer on;
    };

    inline bool IsRed(const PixelBuffer& image, const Spot& at) {
        const GpuLdr::Rgb color = ColorAt(image, at);
        return color[0] > 100 && color[1] < 100;
    }

    /// Every pixel of @p pair that shows the floor farther from the box than the radius of @p stage and the blur's reach has its bytes, and no
    /// pixel got brighter
    inline void ExpectTheOpenFloorToKeepItsBytes(const Pair& pair, const Stage& stage) {
        constexpr float kBlurReach = 0.2f;  // world units, what the blur's window spans at the box
        const Optional<Mat4> toWorld = Renderer3D::ViewProjection(stage.scene.camera, static_cast<float>(kWidth) / static_cast<float>(kHeight)).Inverse();
        ASSERT_TRUE(toWorld);
        Differences wrong;
        size_t open = 0;
        for (uint32_t y = 0; y < kHeight; ++y) {
            for (uint32_t x = 0; x < kWidth; ++x) {
                if (pair.Drop({x, y}) < 0) {
                    wrong.Add({x, y}, "brighter");
                }
                const float ndcX = (static_cast<float>(x) + 0.5f) / static_cast<float>(kWidth) * 2.0f - 1.0f;
                const float ndcY = 1.0f - (static_cast<float>(y) + 0.5f) / static_cast<float>(kHeight) * 2.0f;
                const Vec3 near = toWorld->TransformPoint(Vec3{ndcX, ndcY, 0.0f});
                const Vec3 ray = toWorld->TransformPoint(Vec3{ndcX, ndcY, 1.0f}) - near;
                if (ray.y >= 0.0f || GpuShadow::RayMeetsBox(near, ray, kBox, kBoxHalf)) {
                    continue;
                }
                const Vec3 point = near + ray * (near.y / -ray.y);
                const float acrossX = std::max(std::abs(point.x - kBox.x) - kBoxHalf, 0.0f);
                const float acrossZ = std::max(std::abs(point.z - kBox.z) - kBoxHalf, 0.0f);
                if (std::sqrt(acrossX * acrossX + acrossZ * acrossZ) > stage.scene.ambientOcclusion.radius + kBlurReach) {
                    ++open;
                    if (pair.Drop({x, y}) != 0) {
                        wrong.Add({x, y}, "open floor got darker");
                    }
                }
            }
        }
        EXPECT_GT(open, 10000u);
        wrong.ExpectNone("an occluded picture");
    }

    /// With the ambient light alone the floor at the foot of a box is darker than open floor, at every quality
    inline void ExpectAContactToDarkenTheFloorAtTheFootOfABox(IRenderer& backend) {
        Stage stage(backend);
        stage.AddTheBox();
        stage.scene.ambientOcclusion.radius = kRadius;
        for (const AmbientOcclusionQuality quality : {AmbientOcclusionQuality::Low, AmbientOcclusionQuality::Medium, AmbientOcclusionQuality::High}) {
            SCOPED_TRACE(::testing::Message() << "quality " << static_cast<int>(quality));
            const Pair pair(backend, stage, 1.0f, quality);

            for (const Vec3& foot : {kRightFoot, kFrontFoot}) {
                const Spot at = stage.At(foot);
                EXPECT_GE(pair.Drop(at), kContactDrop) << "the foot at (" << at.x << ", " << at.y << ")";
            }
            ExpectTheOpenFloorToKeepItsBytes(pair, stage);
        }
    }

    /// A plane occludes no point of itself, seen from above and at a low angle
    inline void ExpectAnOpenPlaneToKeepItsBytes(IRenderer& backend) {
        Stage stage(backend);
        stage.scene.ambientOcclusion.radius = kRadius;
        const Vec3 above = stage.scene.camera.position;
        for (const Vec3& eye : {above, Vec3{0.5f, 0.4f, 5.0f}}) {
            stage.scene.camera.position = eye;
            for (const AmbientOcclusionQuality quality : {AmbientOcclusionQuality::Low, AmbientOcclusionQuality::High}) {
                SCOPED_TRACE(::testing::Message() << "from the height " << eye.y << ", quality " << static_cast<int>(quality));
                const Pair pair(backend, stage, 1.0f, quality);
                ExpectSamePicture(pair.on, pair.off, 0, "an open plane");
            }
        }
    }

    /// A box that floats before the camera, farther above the floor than the radius: the floor behind its silhouette gets no halo
    inline void ExpectNoHaloBehindANearObject(IRenderer& backend) {
        Stage stage(backend);
        stage.scene.ambientOcclusion.radius = kRadius;
        stage.AddBox(Vec3{-0.8f, 2.0f, 1.8f}, Vec3{0.8f, 0.8f, 0.8f}, Material{{}, kRed});
        const Pair pair(backend, stage);

        ASSERT_TRUE(IsRed(pair.off, stage.At(Vec3{-0.8f, 2.0f, 2.2f}))) << "the box is in the picture";
        Differences wrong;
        for (uint32_t y = 0; y < kHeight; ++y) {
            for (uint32_t x = 0; x < kWidth; ++x) {
                if (!IsRed(pair.off, {x, y}) && Distance(ColorAt(pair.off, {x, y}), ColorAt(pair.on, {x, y})) != 0) {
                    wrong.Add({x, y}, "differs");
                }
            }
        }
        wrong.ExpectNone("the floor around a floating box");
    }

    /// The occlusion dims the ambient light alone
    inline void ExpectTheSunToStayUndimmed(IRenderer& backend) {
        Stage stage(backend);
        stage.AddTheBox();
        stage.scene.ambientOcclusion.radius = kRadius;
        stage.scene.ambient.intensity = 0.0f;
        stage.scene.light.intensity = 1.0f;
        stage.scene.light.shadow = DirectionalShadow{.radius = 6.0f, .resolution = 512};
        const Pair pair(backend, stage);

        ASSERT_GT(ColorAt(pair.off, stage.At(kRightFoot))[1], 100) << "the sun lights the foot";
        ExpectSamePicture(pair.on, pair.off, 0, "the sun alone");
    }

    inline void ExpectTheRadiusAndTheStrengthToScaleTheOcclusion(IRenderer& backend) {
        Stage stage(backend);
        stage.AddTheBox();
        const Spot near = stage.At(kRightFoot);
        const Spot far = stage.At(Vec3{-0.05f, 0.0f, -0.5f});  // 0.45 from the box

        stage.scene.ambientOcclusion.radius = 0.3f;
        const Pair narrow(backend, stage);
        EXPECT_GE(narrow.Drop(near), kContactDrop);
        EXPECT_EQ(narrow.Drop(far), 0) << "beyond the radius";

        stage.scene.ambientOcclusion.radius = 1.2f;
        const Pair wide(backend, stage);
        EXPECT_GE(wide.Drop(far), kContactDrop / 2) << "a larger radius reaches further";

        const Pair half(backend, stage, 0.5f);
        EXPECT_GT(half.Drop(near), 0);
        EXPECT_LE(half.Drop(near), wide.Drop(near) * 2 / 3) << "a lower strength darkens less";
    }

    /// A near square covers a part of the dark line where the floor meets a wall: the square, far in front of both, keeps its bytes up to its
    /// silhouette, and the floor and the wall stay dark up to it
    inline void ExpectTheBlurNotToBleedAcrossASilhouette(IRenderer& backend) {
        Stage stage(backend);
        stage.AddTheWall();
        stage.LookAtTheWall();
        // Half way from the camera to the corner line, so it is 1.25 above the floor
        stage.AddQuad(Vec3{0.4f, 1.25f, 1.0f}, {0.3f, 0.3f}, Material{{}, kRed});
        stage.scene.ambientOcclusion.radius = 0.6f;
        // The corner line, clear of the square
        const Spot corner = stage.At(Vec3{-1.5f, 0.0f, -2.0f});

        for (const AmbientOcclusionQuality quality : {AmbientOcclusionQuality::Low, AmbientOcclusionQuality::High}) {
            SCOPED_TRACE(::testing::Message() << "quality " << static_cast<int>(quality));
            const Pair pair(backend, stage, 1.0f, quality);
            const int open = pair.Drop(corner);
            ASSERT_GE(open, kContactDrop) << "the corner is dark";

            Differences inside;
            size_t squarePixels = 0;
            size_t edges = 0;
            for (uint32_t y = 0; y < kHeight; ++y) {
                for (uint32_t x = 1; x + 1 < kWidth; ++x) {
                    if (!IsRed(pair.off, {x, y})) {
                        continue;
                    }
                    ++squarePixels;
                    if (pair.Drop({x, y}) != 0) {
                        inside.Add({x, y}, "the near square got darker");
                    }
                    for (const uint32_t beside : {x - 1, x + 1}) {
                        if (y == corner.y && !IsRed(pair.off, {beside, y})) {
                            ++edges;
                            // The taps that fall on the square find nothing, so a part of the darkness is left
                            EXPECT_GE(pair.Drop({beside, y}), open / 3) << "a halo beside the square at x " << beside;
                        }
                    }
                }
            }
            EXPECT_GT(squarePixels, 200u);
            EXPECT_EQ(edges, 2u) << "the corner line runs behind the square";
            inside.ExpectNone("a square before the corner");
        }
    }

    /// A surface material with an environment and a shadow, which takes every texture slot a shader has
    inline void ExpectASurfaceUnderAnEnvironmentAndAShadowToBeOccluded(IRenderer& backend) {
        const GpuEnvironment::Sky sky(backend);
        ASSERT_TRUE(sky.texture);
        const Array<uint8_t, kPixelChannels> flat{128, 128, 255, 255};
        Material mapped = GpuEnvironment::MakeSurface(Color{255, 255, 255, 255}, 0.0f, 1.0f);
        mapped.normalMap = backend.CreateDataTexture(flat.data(), 1, 1);
        ASSERT_TRUE(mapped.normalMap);

        Stage stage(backend);
        stage.scene.instances[0].material = mapped;
        stage.AddTheBox(mapped);
        stage.scene.ambientOcclusion.radius = kRadius;
        stage.scene.environment = sky.Describe(1.0f);
        stage.scene.environment->showSky = false;
        stage.scene.light.intensity = 0.4f;
        stage.scene.light.shadow = DirectionalShadow{.radius = 6.0f, .resolution = 512};
        const Pair pair(backend, stage);

        // The environment and the sun make the foot brighter and the drop of its bytes smaller than under the flat light
        EXPECT_GE(pair.Drop(stage.At(kRightFoot)), kContactDrop / 3);
        EXPECT_GE(pair.Drop(stage.At(kFrontFoot)), kContactDrop / 3);
        EXPECT_EQ(pair.Drop(stage.At(Vec3{1.0f, 0.0f, -0.5f})), 0);
        backend.WaitIdle();
    }

    /// A standing quad whose right half a cutout discards: the floor in front of that half and the floor seen through it stay open
    inline void ExpectDiscardedPixelsToOccludeNothing(IRenderer& backend) {
        const Array<uint8_t, 8> texels{255, 255, 255, 255, 255, 255, 255, 0};
        Material cutout{{}, kRed};
        cutout.texture = backend.CreateTexture(texels.data(), 2, 1, TextureMips::None());
        cutout.alphaCutoff = 0.5f;
        ASSERT_TRUE(cutout.texture);

        Stage stage(backend);
        stage.AddQuad(Vec3{-0.5f, 0.5f, 0.0f}, {1.0f, 0.5f}, cutout);
        stage.scene.ambientOcclusion.radius = 0.4f;
        const Pair pair(backend, stage);

        EXPECT_GE(pair.Drop(stage.At(Vec3{-1.0f, 0.0f, 0.1f})), kContactDrop) << "in front of the solid half";
        EXPECT_EQ(pair.Drop(stage.At(Vec3{0.2f, 0.0f, 0.1f})), 0) << "in front of the discarded half";
        EXPECT_EQ(pair.Drop(stage.At(Vec3{0.2f, 0.0f, -0.1f})), 0) << "seen through the discarded half";
    }

    /// A see-through mesh occludes nothing and takes no occlusion
    inline void ExpectATranslucentMeshNeitherToOccludeNorToBeOccluded(IRenderer& backend) {
        {
            Stage stage(backend);
            stage.scene.ambientOcclusion.radius = kRadius;
            stage.AddTheBox(Material{{}, Color{255, 40, 40, 128}});
            const Pair pair(backend, stage);
            ExpectSamePicture(pair.on, pair.off, 0, "a translucent box on the floor");
        }
        // In the corner, where an opaque quad is darkened. An alpha of 254 is see-through and hides all but a 255th of what is behind
        const Vec3 center{-1.0f, 0.4f, -1.8f};
        for (const uint8_t alpha : {uint8_t{255}, uint8_t{254}}) {
            Stage stage(backend);
            stage.AddTheWall();
            stage.LookAtTheWall();
            stage.AddQuad(center, {0.5f, 0.38f}, Material{{}, Color{255, 40, 40, alpha}});
            stage.scene.ambientOcclusion.radius = 0.6f;
            const Pair pair(backend, stage);

            const Spot low = stage.At(Vec3{center.x, 0.1f, center.z});
            ASSERT_TRUE(IsRed(pair.off, low));
            const int drop = ColorAt(pair.off, low)[0] - ColorAt(pair.on, low)[0];
            if (alpha == 255) {
                EXPECT_GE(drop, kContactDrop) << "the opaque quad";
            } else {
                EXPECT_LE(drop, 1) << "the see-through quad";
            }
        }
    }

    /// A target of another size and shape than the back buffer is occluded at its own, and the back buffer again after it
    inline void ExpectATargetOfAnotherSizeToBeOccluded(IRenderer& backend) {
        constexpr uint32_t kTargetWidth = 200;
        constexpr uint32_t kTargetHeight = 120;
        const IntrusivePtr<IRenderTarget> target = backend.CreateRenderTarget(kTargetWidth, kTargetHeight);
        ASSERT_TRUE(target);
        Stage stage(backend);
        stage.AddTheBox();
        stage.scene.ambientOcclusion.radius = kRadius;
        const Pair before(backend, stage);

        const Stage::Frame off = stage.Capture(backend, 0.0f, AmbientOcclusionQuality::Medium, target);
        const Stage::Frame on = stage.Capture(backend, 1.0f, AmbientOcclusionQuality::Medium, target);
        EXPECT_EQ(off.problems + on.problems, 0u);
        ASSERT_EQ(on.image.width, kTargetWidth);
        ASSERT_EQ(on.image.height, kTargetHeight);
        for (const Vec3& foot : {kRightFoot, kFrontFoot}) {
            const Spot at = stage.At(foot, kTargetWidth, kTargetHeight);
            EXPECT_GE(ColorAt(off.image, at)[1] - ColorAt(on.image, at)[1], kContactDrop);
        }
        const Spot open = stage.At(Vec3{1.0f, 0.0f, -0.5f}, kTargetWidth, kTargetHeight);
        EXPECT_EQ(Distance(ColorAt(off.image, open), ColorAt(on.image, open)), 0);

        const Stage::Frame after = stage.Capture(backend, 1.0f);
        EXPECT_EQ(after.problems, 0u);
        ExpectSamePicture(after.image, before.on, 0, "the back buffer after the target");
    }

    /// Turned off again, a renderer gives the pixels of one that never had the effect
    inline void ExpectNoTraceOfAnOcclusionTurnedOff(IRenderer& backend) {
        const auto arrange = [](Stage& stage) {
            stage.AddTheBox();
            stage.scene.ambientOcclusion.radius = kRadius;
            stage.scene.light.intensity = 0.4f;
            stage.scene.light.shadow = DirectionalShadow{.radius = 6.0f, .resolution = 512};
        };
        Stage never(backend);
        arrange(never);
        const Stage::Frame wanted = never.Capture(backend, 0.0f);
        Stage used(backend);
        arrange(used);
        const Stage::Frame occluded = used.Capture(backend, 1.0f, AmbientOcclusionQuality::High);

        const Stage::Frame again = used.Capture(backend, 0.0f);

        EXPECT_EQ(wanted.problems + occluded.problems + again.problems, 0u);
        ASSERT_GT(Distance(ColorAt(occluded.image, used.At(kRightFoot)), ColorAt(wanted.image, used.At(kRightFoot))), 0) << "the effect was on";
        ExpectSamePicture(again.image, wanted.image, 0, "after the effect");
    }

}  // namespace BECore::Tests::GpuAmbientOcclusion
