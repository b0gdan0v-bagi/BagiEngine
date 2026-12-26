#pragma once

// The depth of Renderer3D's lit pass as the post chain reads it, on pixels, through the depth and normal views (PostSettings::view). The tests
// of the GPU backends call these cases, so they expect the same pixels of each; every case takes a started backend with a back buffer of
// GpuHdr::kWidth x kHeight. No picture is symmetric under either mirror, so a flipped row or column shows. The quads are placed in pixels: the
// camera's vertical field of view makes the picture's half height at a distance half that distance, and no pixel centre lies on an edge.

#include <BECore/Math/Mat4.h>
#include <BECore/Renderer/Render3D/Billboard.h>
#include <BECore/Renderer/Render3D/Renderer3D.h>
#include <BECore/Renderer/Render3D/Scene3D.h>
#include <Common/GpuLdrCases.h>
#include <Common/GpuQuads.h>
#include <cmath>
#include <cstdint>
#include <gtest/gtest.h>

namespace BECore::Tests::GpuDepth {

    using GpuHdr::DrawsIntoFloatTargets;
    using GpuHdr::kHeight;
    using GpuHdr::kWidth;
    using GpuLdr::ColorAt;
    using GpuLdr::Differences;
    using GpuLdr::Distance;
    using GpuLdr::ExpectColor;
    using GpuLdr::ExpectSamePicture;
    using GpuLdr::Rgb;
    using GpuLdr::Spot;

    inline constexpr float kNear = 2.0f;
    inline constexpr float kFar = 12.0f;
    inline constexpr float kCameraDistance = 8.0f;  ///< the plane z = 0 is this far, a pixel there a sixth of a unit
    inline constexpr float kFrontZ = 4.0f;          ///< 4 from the camera: a pixel there is a twelfth of a unit
    inline constexpr float kTilt = 0.4f;            ///< radians; a quad of kBackdrop turned this far still covers the picture inside the planes
    inline constexpr Vec2 kBackdrop{9.0f, 6.5f};    ///< half sizes of a quad that covers the whole picture
    inline const Color kBillboardColor{255, 0, 0, 255};

    // The grey of a distance in the depth view: the share of the way from the near plane to the far one
    inline const Rgb kGreyOfPlane{153, 153, 153};  // kCameraDistance
    inline const Rgb kGreyOfFront{51, 51, 51};     // kCameraDistance - kFrontZ
    inline const Rgb kNothing{255, 255, 255};
    inline const Rgb kNoNormal{0, 0, 0};

    /// A quad of the half sizes @p half about @p center, turned by @p rotation
    inline Mat4 Placed(const Vec3& center, const Vec2& half, const Mat4& rotation = Mat4::Identity()) {
        return Mat4::Translation(center) * rotation * Mat4::Scale(Vec3{half.x, half.y, 1.0f});
    }

    /// The bytes of the normals view for a surface turned by @p rotation from facing the camera
    inline Rgb NormalBytes(const Mat4& rotation) {
        const Vec3 normal = rotation.TransformPoint(Vec3{0.0f, 0.0f, 1.0f});
        const auto byte = [](float component) { return static_cast<int>(std::lround((component * 0.5f + 0.5f) * 255.0f)); };
        return {byte(normal.x), byte(normal.y), byte(normal.z)};
    }

    /// Quads before a camera that looks down -Z, drawn by a Renderer3D the case keeps across its pictures
    struct Scene {
        explicit Scene(IRenderer& backend) {
            if (IGpuDevice* device = backend.GetGpuDevice()) {
                quad = Mesh::Create(*device, QuadData(-1.0f, -1.0f, 1.0f, 1.0f, 0.0f), "quad"_intern);
            }
            EXPECT_TRUE(quad);
            scene.camera.position = Vec3{0.0f, 0.0f, kCameraDistance};
            scene.camera.fovYRadians = 2.0f * std::atan(0.5f);
            scene.camera.nearPlane = kNear;
            scene.camera.farPlane = kFar;
            scene.light.direction = Vec3{0.0f, 0.0f, -1.0f};
            scene.post.tonemap = Tonemap::Aces;
        }

        void Add(const Mat4& model, const Material& material = {}) {
            scene.instances.push_back(MeshInstance{quad.Get(), material, model});
        }

        /// Two quads at different distances: the far one in the upper left, the near one in the lower right
        void AddTwoDistances() {
            Add(Placed({-2.5f, 1.5f, 0.0f}, {1.0f, 1.0f}));
            Add(Placed({1.25f, -0.75f, kFrontZ}, {0.5f, 0.5f}));
        }

        struct Frame {
            PixelBuffer image;
            size_t problems = 0;  ///< the errors and warnings the frame logged
        };

        /// One frame of @p view into the back buffer, or into @p target, read back
        Frame Capture(IRenderer& backend, PostView view, const IntrusivePtr<IRenderTarget>& target = {}) {
            scene.post.view = view;
            const LogRecorder log;
            const auto render = [&] {
                PassDesc pass;
                pass.target = target.Get();
                pass.colorLoadOp = target ? PassLoadOp::Clear : PassLoadOp::Load;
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

        Scene3D scene;
        IntrusivePtr<Mesh> quad;
        Renderer3D renderer3D;
    };

    /// The depth view shows the near plane black, the far one white and the distances between as their share; what no mesh covers is white
    inline void ExpectTheDepthViewToShowTheDistances(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        Scene scene(backend);
        scene.AddTwoDistances();

        const Scene::Frame depth = scene.Capture(backend, PostView::Depth);

        EXPECT_EQ(depth.problems, 0u);
        ExpectColor(depth.image, {17, 15}, kGreyOfPlane, kPixelTolerance, "the far quad");
        ExpectColor(depth.image, {47, 33}, kGreyOfFront, kPixelTolerance, "the near quad");
        ExpectColor(depth.image, {47, 15}, kNothing, kPixelTolerance, "the mirror image in x of the far quad");
        ExpectColor(depth.image, {17, 33}, kNothing, kPixelTolerance, "the mirror image in y of the far quad");
    }

    /// Every pixel of a plane that fills the picture, the border's included, shows the plane's normal: facing the camera and turned either way about
    /// X and about Y
    inline void ExpectTheNormalsViewToShowEachTilt(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        Scene scene(backend);
        scene.Add(Mat4::Identity());
        for (const Mat4& rotation : {Mat4::Identity(), Mat4::RotationX(kTilt), Mat4::RotationX(-kTilt), Mat4::RotationY(kTilt), Mat4::RotationY(-kTilt)}) {
            scene.scene.instances[0].model = Placed({}, kBackdrop, rotation);
            const Rgb wanted = NormalBytes(rotation);
            SCOPED_TRACE(::testing::Message() << "the normal " << wanted[0] << ", " << wanted[1] << ", " << wanted[2]);

            const Scene::Frame normals = scene.Capture(backend, PostView::Normals);

            EXPECT_EQ(normals.problems, 0u);
            Differences wrong;
            for (uint32_t y = 0; y < kHeight; ++y) {
                for (uint32_t x = 0; x < kWidth; ++x) {
                    if (Distance(ColorAt(normals.image, {x, y}), wanted) > kPixelTolerance) {
                        wrong.Add({x, y}, "not the plane's normal");
                    }
                }
            }
            wrong.ExpectNone("a tilted plane");
        }
    }

    /// At a silhouette, against the background and against a surface behind, a pixel keeps the normal of its own surface
    inline void ExpectSilhouettesToKeepTheSurfaceNormal(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        Scene scene(backend);
        scene.Add(Mat4::Identity());
        const Spot middle = GpuLdr::Middle();
        for (const Mat4& rotation : {Mat4::RotationX(kTilt), Mat4::RotationY(kTilt)}) {
            scene.scene.instances[0].model = Placed({}, {2.0f, 2.0f}, rotation);
            const Scene::Frame normals = scene.Capture(backend, PostView::Normals);
            const Rgb wanted = NormalBytes(rotation);

            ExpectColor(normals.image, {2, 2}, kNoNormal, kPixelTolerance, "the background");
            // The first covered pixel of the middle row and column from each side
            const auto expectAtTheEdge = [&](Spot at, int stepX, int stepY) {
                while (at.x < kWidth && at.y < kHeight && Distance(ColorAt(normals.image, at), kNoNormal) <= kPixelTolerance) {
                    at = {at.x + static_cast<uint32_t>(stepX), at.y + static_cast<uint32_t>(stepY)};
                }
                ExpectColor(normals.image, at, wanted, kPixelTolerance, "just inside the silhouette");
            };
            expectAtTheEdge({0, middle.y}, 1, 0);
            expectAtTheEdge({kWidth - 1, middle.y}, -1, 0);
            expectAtTheEdge({middle.x, 0}, 0, 1);
            expectAtTheEdge({middle.x, kHeight - 1}, 0, -1);
        }

        // A facing square of 18 pixels before a turned backdrop: every pixel is of one of the two, up to the edge between them
        scene.scene.instances[0].model = Placed({}, kBackdrop, Mat4::RotationY(kTilt));
        scene.Add(Placed({0.0f, 0.0f, kFrontZ}, {0.75f, 0.75f}));
        const Scene::Frame normals = scene.Capture(backend, PostView::Normals);
        const Rgb front = NormalBytes(Mat4::Identity());
        const Rgb back = NormalBytes(Mat4::RotationY(kTilt));
        Differences wrong;
        for (uint32_t y = 0; y < kHeight; ++y) {
            for (uint32_t x = 0; x < kWidth; ++x) {
                const bool inSquare = x >= 23 && x < 41 && y >= 15 && y < 33;
                if (Distance(ColorAt(normals.image, {x, y}), inSquare ? front : back) > kPixelTolerance) {
                    wrong.Add({x, y}, "not the normal of its surface");
                }
            }
        }
        wrong.ExpectNone("a square before a backdrop");
    }

    /// A translucent mesh writes its depth; a billboard does not, and neither does a pixel a cutout discards, which shows what is behind it
    inline void ExpectOnlyMeshPixelsToWriteDepth(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        Scene scene(backend);
        scene.Add(Placed({}, kBackdrop));
        Material translucent;
        translucent.tint = Color{255, 255, 255, 128};
        scene.Add(Placed({-0.75f, 0.5f, kFrontZ}, {0.25f, 0.25f}), translucent);
        // The left texel is solid and the right one empty
        const Array<uint8_t, 8> texels{255, 255, 255, 255, 255, 255, 255, 0};
        Material cutout;
        cutout.texture = backend.CreateTexture(texels.data(), 2, 1, TextureMips::None());
        cutout.alphaCutoff = 0.5f;
        ASSERT_TRUE(cutout.texture);
        scene.Add(Placed({0.0f, -0.5f, kFrontZ}, {0.5f, 0.25f}), cutout);
        const Billboard billboard{.position = Vec3{0.75f, 0.5f, kFrontZ}, .size = Vec2{0.5f, 0.5f}, .color = kBillboardColor};
        scene.scene.billboardGroups.push_back(BillboardGroup{.billboards = {&billboard, 1}});

        const Scene::Frame picture = scene.Capture(backend, PostView::Picture);
        const Scene::Frame depth = scene.Capture(backend, PostView::Depth);

        EXPECT_EQ(depth.problems, 0u);
        const Spot onBillboard{41, 18};
        ASSERT_GT(Distance(ColorAt(picture.image, onBillboard), ColorAt(picture.image, {50, 8})), 40) << "the billboard is in the picture";
        ExpectColor(depth.image, onBillboard, kGreyOfPlane, kPixelTolerance, "a billboard");
        ExpectColor(depth.image, {23, 18}, kGreyOfFront, kPixelTolerance, "a translucent mesh");
        ExpectColor(depth.image, {29, 30}, kGreyOfFront, kPixelTolerance, "a solid pixel of a cutout");
        ExpectColor(depth.image, {35, 30}, kGreyOfPlane, kPixelTolerance, "a discarded pixel of a cutout");
    }

    /// The depth read is the camera's with a shadow map drawn and bound in the same frame
    inline void ExpectAShadowedSceneToShowTheCameraDepth(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        Scene scene(backend);
        scene.AddTwoDistances();
        const Scene::Frame plain = scene.Capture(backend, PostView::Depth);
        scene.scene.light.direction = Vec3{-1.0f, -1.0f, -1.0f};
        scene.scene.light.shadow = DirectionalShadow{.radius = 8.0f, .resolution = 128};

        const Scene::Frame shadowed = scene.Capture(backend, PostView::Depth);

        EXPECT_EQ(shadowed.problems, 0u);
        ExpectColor(shadowed.image, {47, 33}, kGreyOfFront, kPixelTolerance, "the near quad");
        ExpectSamePicture(shadowed.image, plain.image, kPixelTolerance, "the depth view of a shadowed scene");
    }

    /// A target of another size and shape than the back buffer is viewed at its own, and the back buffer again after it
    inline void ExpectAViewOfATargetOfAnotherSize(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        constexpr uint32_t kTargetWidth = 80;
        constexpr uint32_t kTargetHeight = 40;
        const IntrusivePtr<IRenderTarget> target = backend.CreateRenderTarget(kTargetWidth, kTargetHeight);
        ASSERT_TRUE(target);
        Scene scene(backend);
        scene.AddTwoDistances();

        const Scene::Frame depth = scene.Capture(backend, PostView::Depth, target);

        EXPECT_EQ(depth.problems, 0u);
        ASSERT_EQ(depth.image.width, kTargetWidth);
        ASSERT_EQ(depth.image.height, kTargetHeight);
        ExpectColor(depth.image, {27, 12}, kGreyOfPlane, kPixelTolerance, "the far quad");
        ExpectColor(depth.image, {52, 27}, kGreyOfFront, kPixelTolerance, "the near quad");
        ExpectColor(depth.image, {52, 12}, kNothing, kPixelTolerance, "no quad");

        scene.scene.instances.clear();
        scene.Add(Placed({}, {2.0f, 2.0f}, Mat4::RotationY(kTilt)));
        const Scene::Frame normals = scene.Capture(backend, PostView::Normals, target);
        ExpectColor(normals.image, {kTargetWidth / 2, kTargetHeight / 2}, NormalBytes(Mat4::RotationY(kTilt)), kPixelTolerance, "a turned quad in the target");

        const Scene::Frame back = scene.Capture(backend, PostView::Normals);
        EXPECT_EQ(back.problems, 0u);
        ExpectColor(back.image, GpuLdr::Middle(), NormalBytes(Mat4::RotationY(kTilt)), kPixelTolerance, "the same quad in the back buffer");
    }

    /// Back on the picture, a renderer that drew the views gives the pixels of one that never did, the bloom and FXAA included
    inline void ExpectNoTraceOfAViewTurnedOff(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        const auto arrange = [](Scene& scene) {
            scene.scene.light.intensity = 3.0f;
            scene.scene.post.bloom.strength = 1.0f;
            scene.scene.post.ldr.fxaa = true;
            scene.Add(Placed({-0.5f, 0.5f, 0.0f}, {2.0f, 1.5f}, Mat4::RotationZ(kTilt)));
        };
        Scene never(backend);
        arrange(never);
        const Scene::Frame wanted = never.Capture(backend, PostView::Picture);
        Scene viewed(backend);
        arrange(viewed);
        const Scene::Frame depth = viewed.Capture(backend, PostView::Depth);
        viewed.Capture(backend, PostView::Normals);

        const Scene::Frame picture = viewed.Capture(backend, PostView::Picture);

        EXPECT_EQ(picture.problems, 0u);
        ASSERT_GT(Distance(ColorAt(depth.image, {2, 2}), ColorAt(wanted.image, {2, 2})), 40) << "the view replaced the picture";
        ExpectSamePicture(picture.image, wanted.image, 0, "after the views");
    }

}  // namespace BECore::Tests::GpuDepth
