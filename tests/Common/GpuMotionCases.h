#pragma once

// The motion vectors of Renderer3D on pixels, read through the view PostView::Motion: red and green are the motion around mid grey, blue the
// reactive share above it. The tests of the GPU backends call these cases, so they expect the same pixels of each; every case takes a started
// backend with a back buffer of kWidth x kHeight. The expected motion is that of MotionVectors.h for the point under a pixel's centre; no
// picture is symmetric under either mirror, so a flipped row, column or sign shows.

#include <BECore/Math/Mat4.h>
#include <BECore/Renderer/Material/MaterialResource.h>
#include <BECore/Renderer/Render3D/InstanceSet.h>
#include <BECore/Renderer/Render3D/MotionVectors.h>
#include <BECore/Renderer/Render3D/Renderer3D.h>
#include <BECore/Renderer/Render3D/Scene3D.h>
#include <Common/GpuHdrCases.h>
#include <Common/GpuQuads.h>
#include <Common/LogRecorder.h>
#include <cmath>
#include <cstdint>
#include <gtest/gtest.h>
#include <numbers>

namespace BECore::Tests::GpuMotion {

    using GpuHdr::DrawsIntoFloatTargets;

    // Wider than high, so that the two axes of a motion differ
    inline constexpr uint32_t kWidth = 160;
    inline constexpr uint32_t kHeight = 120;
    inline constexpr float kAspect = static_cast<float>(kWidth) / static_cast<float>(kHeight);

    /// What one level of a channel is in the view, and a little more for the rounding of a driver
    inline constexpr float kMotionTolerance = 1.6f / (255.0f * kMotionViewScale);
    inline constexpr float kShareTolerance = 4.0f / 255.0f;

    /// The pixels [left, right) x [top, bottom) of a picture
    struct PixelRect {
        uint32_t left = 0;
        uint32_t top = 0;
        uint32_t right = 0;
        uint32_t bottom = 0;
    };

    inline constexpr PixelRect kWholePicture{0, 0, kWidth, kHeight};

    /// What a pixel of the view says
    struct Sample {
        Vec2 motion;
        float share = 0.0f;  ///< the reactive one
    };

    inline Sample SampleAt(const PixelBuffer& image, uint32_t x, uint32_t y) {
        const size_t offset = (static_cast<size_t>(y) * image.width + x) * kPixelChannels;
        if (x >= image.width || y >= image.height || offset + kPixelChannels > image.rgba.size()) {
            ADD_FAILURE() << "no pixel (" << x << ", " << y << ") in an image of " << image.width << " x " << image.height;
            return {};
        }
        const auto value = [&](size_t channel) { return static_cast<float>(image.rgba[offset + channel]) / 255.0f - 0.5f; };
        return {Vec2{value(0), value(1)} * (1.0f / kMotionViewScale), value(2) * 2.0f};
    }

    inline void ExpectMotion(const PixelBuffer& image, uint32_t x, uint32_t y, const Vec2& wanted, const char* what) {
        SCOPED_TRACE(::testing::Message() << what << " at (" << x << ", " << y << ")");
        const Sample got = SampleAt(image, x, y);
        EXPECT_NEAR(got.motion.x, wanted.x, kMotionTolerance);
        EXPECT_NEAR(got.motion.y, wanted.y, kMotionTolerance);
    }

    inline void ExpectShare(const PixelBuffer& image, uint32_t x, uint32_t y, float wanted, const char* what) {
        SCOPED_TRACE(::testing::Message() << what << " at (" << x << ", " << y << ")");
        EXPECT_NEAR(SampleAt(image, x, y).share, wanted, kShareTolerance);
    }

    /// A camera at the origin looking down -Z and a Renderer3D the case keeps across its pictures
    struct Scene {
        explicit Scene(IRenderer& backend) : device(backend.GetGpuDevice()) {
            if (device) {
                quad = Mesh::Create(*device, QuadData(-1.0f, -1.0f, 1.0f, 1.0f, 0.0f), "quad"_intern);
            }
            EXPECT_TRUE(quad);
            // Half the picture's height at a distance is half that distance, so a pixel there is distance / kHeight wide
            scene.camera.fovYRadians = 2.0f * std::atan(0.5f);
            scene.camera.position = Vec3{0.0f, 0.0f, 0.0f};
            scene.camera.target = Vec3{0.0f, 0.0f, -1.0f};
            scene.camera.nearPlane = 0.5f;
            scene.camera.farPlane = 100.0f;
            scene.post.tonemap = Tonemap::Aces;
            scene.post.view = PostView::Motion;
        }

        /// A quad that covers @p rect of the picture of the first camera at the view depth @p depth
        MeshInstance& Add(const PixelRect& rect, float depth, uint8_t alpha = 255) {
            const float pixel = depth / static_cast<float>(kHeight);
            const Vec3 center{(static_cast<float>(rect.left + rect.right) - static_cast<float>(kWidth)) * 0.5f * pixel,
                              (static_cast<float>(kHeight) - static_cast<float>(rect.top + rect.bottom)) * 0.5f * pixel, -depth};
            const Vec3 half{static_cast<float>(rect.right - rect.left) * 0.5f * pixel, static_cast<float>(rect.bottom - rect.top) * 0.5f * pixel, 1.0f};
            scene.instances.push_back(MeshInstance{quad.Get(), Material{{}, Color{90, 90, 90, alpha}}, Mat4::Translation(center) * Mat4::Scale(half)});
            return scene.instances.back();
        }

        [[nodiscard]] CameraView View() const {
            return {scene.camera, kAspect};
        }

        PixelBuffer Capture(IRenderer& backend) {
            const LogRecorder log;
            PixelBuffer image = CaptureFrame(backend, Color{0, 0, 0, 255}, [&] {
                PassDesc pass;
                pass.colorLoadOp = PassLoadOp::Load;
                const std::expected<void, String> drawn = renderer3D.Render(backend, scene, pass);
                EXPECT_TRUE(drawn.has_value()) << drawn.error().c_str();
            });
            LogEvent::Flush();
            EXPECT_EQ(log.Count(LogLevel::Error, {}) + log.Count(LogLevel::Warning, {}), 0u);
            return image;
        }

        IGpuDevice* device = nullptr;
        Scene3D scene;
        IntrusivePtr<Mesh> quad;
        Renderer3D renderer3D;
    };

    /// The ray through the centre of the pixel (@p x, @p y) of @p camera; its parameter is the view depth
    inline Ray3 RayOfPixel(const Camera3D& camera, uint32_t x, uint32_t y) {
        const Vec2 ndc{(static_cast<float>(x) + 0.5f) / static_cast<float>(kWidth) * 2.0f - 1.0f, 1.0f - (static_cast<float>(y) + 0.5f) / static_cast<float>(kHeight) * 2.0f};
        return camera.MakeRay(ndc, kAspect);
    }

    /// The point under that pixel on the plane z = -@p depth
    inline Vec3 PointOfPixel(const Camera3D& camera, uint32_t x, uint32_t y, float depth) {
        const Ray3 ray = RayOfPixel(camera, x, y);
        return ray.origin + ray.direction * ((-depth - ray.origin.z) / ray.direction.z);
    }

    /// A camera that moved, turned and rolled: every surface and the sky get the motion of their own distance, on both axes
    inline void ExpectTheCameraToMoveEverySurfaceByItsDistance(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        constexpr float kNear = 4.0f;
        constexpr float kFar = 10.0f;
        Scene scene(backend);
        scene.Add({0, 60, 70, 120}, kNear);
        scene.Add({90, 0, 160, 60}, kFar);

        const PixelBuffer first = scene.Capture(backend);
        ExpectMotion(first, 30, 90, {}, "the first picture, a surface");
        ExpectMotion(first, 30, 25, {}, "the first picture, the sky");

        const CameraView before = scene.View();
        scene.scene.camera.position = Vec3{0.08f, -0.05f, 0.0f};
        scene.scene.camera.target = scene.scene.camera.position + Vec3{0.02f, 0.012f, -1.0f};
        scene.scene.camera.up = Vec3{std::sin(0.03f), std::cos(0.03f), 0.0f};
        const PixelBuffer moved = scene.Capture(backend);

        const auto surface = [&](uint32_t x, uint32_t y, float depth, const char* what) {
            const Vec3 point = PointOfPixel(scene.scene.camera, x, y, depth);
            const Vec2 wanted = PointMotion(scene.View(), before, point, point);
            EXPECT_GT(std::hypot(wanted.x, wanted.y), 4.0f * kMotionTolerance) << what;
            ExpectMotion(moved, x, y, wanted, what);
        };
        surface(20, 85, kNear, "the near surface");
        surface(50, 105, kNear, "the near surface");
        surface(115, 20, kFar, "the far surface");
        surface(145, 40, kFar, "the far surface");
        for (const auto& [x, y] : {Pair<uint32_t, uint32_t>{15, 12}, {60, 35}, {135, 105}}) {
            ExpectMotion(moved, x, y, SkyMotion(scene.View(), before, RayOfPixel(scene.scene.camera, x, y).direction), "the sky");
        }
    }

    /// A bar that moved over a still background has its own motion, the background none, where the bar was too
    inline void ExpectAMovedBarToHaveItsOwnMotion(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        constexpr float kDepth = 4.0f;
        Scene scene(backend);
        scene.Add(kWholePicture, 8.0f);
        scene.Add({70, 20, 90, 100}, kDepth).motionId = 1;
        scene.Capture(backend);

        const Vec3 way{0.12f, -0.08f, 0.0f};
        scene.scene.instances[1].model = Mat4::Translation(way) * scene.scene.instances[1].model;
        const PixelBuffer moved = scene.Capture(backend);

        for (const auto& [x, y] : {Pair<uint32_t, uint32_t>{80, 40}, {87, 95}, {78, 25}}) {
            const Vec3 point = PointOfPixel(scene.scene.camera, x, y, kDepth);
            const Vec2 wanted = PointMotion(scene.View(), scene.View(), point, point - way);
            EXPECT_GT(wanted.x, 4.0f * kMotionTolerance) << "to the right";
            EXPECT_GT(wanted.y, 4.0f * kMotionTolerance) << "and down";
            ExpectMotion(moved, x, y, wanted, "the bar");
        }
        ExpectMotion(moved, 71, 60, {}, "where the bar was");
        ExpectMotion(moved, 20, 20, {}, "the background");
        ExpectMotion(moved, 140, 100, {}, "the background");
    }

    /// A moved bar writes nothing where a nearer wall hides it
    inline void ExpectAHiddenMeshToWriteNoMotion(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        constexpr float kDepth = 6.0f;
        Scene scene(backend);
        scene.Add({0, 0, 80, 120}, 3.0f);
        scene.Add({60, 30, 100, 90}, kDepth).motionId = 1;
        scene.Capture(backend);

        const Vec3 way{0.15f, 0.1f, 0.0f};
        scene.scene.instances[1].model = Mat4::Translation(way) * scene.scene.instances[1].model;
        const PixelBuffer moved = scene.Capture(backend);

        const Vec3 point = PointOfPixel(scene.scene.camera, 93, 60, kDepth);
        ExpectMotion(moved, 93, 60, PointMotion(scene.View(), scene.View(), point, point - way), "the part that is seen");
        ExpectMotion(moved, 70, 60, {}, "the wall before the bar");
        ExpectMotion(moved, 76, 40, {}, "the wall before the bar");
    }

    /// A mesh of a `cull="Front"` material, turned so that its back face is seen: that face is drawn, and it has the mesh's motion
    inline void ExpectAFrontCulledMeshToWriteTheMotionOfTheFaceItShows(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        constexpr float kDepth = 4.0f;
        MaterialAsset asset;
        asset.cull = CullMode::Front;
        const IntrusivePtr<MaterialResource> inside = MaterialResource::Create("inside.material.xml"_intern, asset);
        Scene scene(backend);
        scene.Add(kWholePicture, 8.0f);
        MeshInstance& bar = scene.Add({70, 20, 90, 100}, kDepth);
        bar.model = bar.model * Mat4::RotationY(std::numbers::pi_v<float>);
        inside->Apply(bar.material);
        bar.motionId = 1;
        scene.Capture(backend);

        const Vec3 way{0.12f, -0.08f, 0.0f};
        scene.scene.instances[1].model = Mat4::Translation(way) * scene.scene.instances[1].model;
        const PixelBuffer moved = scene.Capture(backend);

        for (const auto& [x, y] : {Pair<uint32_t, uint32_t>{80, 40}, {87, 95}}) {
            const Vec3 point = PointOfPixel(scene.scene.camera, x, y, kDepth);
            ExpectMotion(moved, x, y, PointMotion(scene.View(), scene.View(), point, point - way), "the face that is seen");
        }
        ExpectMotion(moved, 20, 20, {}, "the background");
    }

    /// A see-through skinned quad bent by its upper joint: each height moves by its own share, and the quad is as reactive as it covers
    inline void ExpectASkinnedBendToMoveEachHeightByItsShare(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        constexpr float kDepth = 4.0f;
        constexpr float kHalfHeight = 0.8f;
        constexpr float kBend = 0.2f;
        constexpr uint8_t kAlpha = 128;
        Scene scene(backend);
        ASSERT_TRUE(scene.device);
        Vector<SkinnedVertex3D> vertices;
        for (const Vec2& corner : {Vec2{-1.0f, -1.0f}, Vec2{1.0f, -1.0f}, Vec2{1.0f, 1.0f}, Vec2{-1.0f, 1.0f}}) {
            const uint8_t joint = corner.y > 0.0f ? 1 : 0;
            vertices.push_back(SkinnedVertex3D{{corner.x * 0.6f, corner.y * kHalfHeight, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.5f, 0.5f}, {joint, 0, 0, 0}, {1.0f, 0.0f, 0.0f, 0.0f}});
        }
        const Vector<uint32_t> indices{0, 1, 2, 0, 2, 3};
        const IntrusivePtr<Mesh> body = Mesh::CreateSkinned(*scene.device, {vertices.data(), vertices.size()}, {indices.data(), indices.size()});
        ASSERT_TRUE(body);
        Array<Mat4, 2> pose{Mat4::Identity(), Mat4::Identity()};
        scene.Add(kWholePicture, 8.0f);
        MeshInstance instance{body.Get(), Material{{}, Color{90, 90, 90, kAlpha}}, Mat4::Translation(Vec3{0.0f, 0.0f, -kDepth})};
        instance.motionId = 1;
        instance.joints = {pose.data(), pose.size()};
        scene.scene.instances.push_back(instance);
        scene.Capture(backend);

        pose[1] = Mat4::Translation(Vec3{kBend, 0.0f, 0.0f});
        const PixelBuffer bent = scene.Capture(backend);

        for (const uint32_t y : {40u, 60u, 80u}) {
            const Vec3 point = PointOfPixel(scene.scene.camera, 80, y, kDepth);
            const float share = (point.y + kHalfHeight) / (2.0f * kHalfHeight);
            ExpectMotion(bent, 80, y, PointMotion(scene.View(), scene.View(), point, point - Vec3{kBend * share, 0.0f, 0.0f}), "the bent quad");
            ExpectShare(bent, 80, y, static_cast<float>(kAlpha) / 255.0f, "the see-through quad");
        }
        ExpectMotion(bent, 20, 60, {}, "the background");
        ExpectShare(bent, 20, 60, 0.0f, "the background");
    }

    /// A copy of a set that the wind bends moves as far as the wind moved it, more at the top; a rigid copy and a still wind move nothing
    inline void ExpectASwayingSetToHaveTheWindsMotion(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        constexpr float kDepth = 4.0f;
        constexpr float kHalfHeight = 0.9f;
        constexpr float kPostX = -0.9f;
        constexpr float kBend = 0.1f;
        Scene scene(backend);
        ASSERT_TRUE(scene.device);
        scene.Add(kWholePicture, 8.0f);
        const Material material{{}, Color{90, 90, 90, 255}};
        const auto copy = [&](float x) {
            return InstanceBatches::MakeData(MeshInstance{scene.quad.Get(), material, Mat4::Translation(Vec3{x, 0.0f, -kDepth}) * Mat4::Scale(Vec3{0.25f, kHalfHeight, 1.0f})});
        };
        Array<InstanceData, 2> data{copy(kPostX), copy(0.9f)};
        InstanceBatches::Bend(data[0], kBend, Vec3{kPostX, -kHalfHeight, -kDepth}, 0.0f);
        const IntrusivePtr<IGpuBuffer> buffer = scene.device->CreateBuffer({BufferUsage::Vertex, sizeof(data), "MotionCases"_intern}, {reinterpret_cast<const std::byte*>(data.data()), sizeof(data)});
        ASSERT_TRUE(buffer);
        const InstanceGroup group{.bounds = {Vec3{-2.0f, -kHalfHeight, -kDepth}, Vec3{2.0f, kHalfHeight, -kDepth}}, .count = 2, .sway = 1.0f};
        scene.scene.instanceSets = {InstanceSet{scene.quad.Get(), material, buffer.Get(), {&group, 1}}};
        scene.scene.wind = Wind3D{.strength = 1.0f, .gusts = 0.0f};
        const auto offsetAtTheTop = [&] { return WindOffset(MakeWindConstants(scene.scene.wind), Vec4{kPostX, -kHalfHeight, -kDepth, 0.0f}, kBend, kHalfHeight).x; };
        scene.Capture(backend);
        const float before = offsetAtTheTop();

        // A quarter of a swing later
        scene.scene.wind.time = 0.25 / static_cast<double>(scene.scene.wind.swayFrequency);
        const float now = offsetAtTheTop();
        const PixelBuffer swayed = scene.Capture(backend);

        // The vertex stage bends the corners, so between them the way is linear in the height
        for (const uint32_t y : {40u, 60u, 80u}) {
            const float height = PointOfPixel(scene.scene.camera, 0, y, kDepth).y;
            const float share = (height + kHalfHeight) / (2.0f * kHalfHeight);
            // The pixel nearest the middle of the leaning copy at this height
            const float pixelWidth = kDepth / static_cast<float>(kHeight);
            const uint32_t x = static_cast<uint32_t>((kPostX + now * share) / pixelWidth + static_cast<float>(kWidth) * 0.5f);
            const Vec3 point = PointOfPixel(scene.scene.camera, x, y, kDepth);
            const Vec2 wanted = PointMotion(scene.View(), scene.View(), point, point - Vec3{(now - before) * share, 0.0f, 0.0f});
            ExpectMotion(swayed, x, y, wanted, "the bending copy");
        }
        const float top = (now - before) * kDepth / static_cast<float>(kHeight);
        EXPECT_GT(std::abs(top), 0.0f) << "the wind moved";
        const float rigidX = 0.9f / (kDepth / static_cast<float>(kHeight)) + static_cast<float>(kWidth) * 0.5f;
        ExpectMotion(swayed, static_cast<uint32_t>(rigidX), 45, {}, "the rigid copy of the set");
        ExpectMotion(swayed, 80, 60, {}, "the background");

        const PixelBuffer still = scene.Capture(backend);
        for (const uint32_t y : {40u, 60u, 80u}) {
            const float height = PointOfPixel(scene.scene.camera, 0, y, kDepth).y;
            const uint32_t x = static_cast<uint32_t>((kPostX + now * (height + kHalfHeight) / (2.0f * kHalfHeight)) / (kDepth / static_cast<float>(kHeight)) + static_cast<float>(kWidth) * 0.5f);
            ExpectMotion(still, x, y, {}, "the copy in a wind that stands still");
        }
    }

    /// Billboards and see-through instances mark the pixels they cover as reactive, by their alpha, where nothing is before them
    inline void ExpectParticlesAndSeeThroughMeshesToBeReactive(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        constexpr uint8_t kHalf = 128;
        constexpr uint8_t kQuarter = 64;
        constexpr float kDepth = 4.0f;
        Scene scene(backend);
        // A wall over the left, the sky over the rest
        scene.Add({0, 0, 50, 120}, 3.0f);
        scene.Add({100, 70, 150, 110}, 5.0f, kQuarter);
        scene.Add({5, 10, 45, 50}, 5.0f, kQuarter);
        const float pixel = kDepth / static_cast<float>(kHeight);
        const auto billboard = [&](float x, float y) {
            return Billboard{.position = Vec3{(x - static_cast<float>(kWidth) * 0.5f) * pixel, (static_cast<float>(kHeight) * 0.5f - y) * pixel, -kDepth},
                             .size = Vec2{20.0f * pixel, 20.0f * pixel},
                             .color = Color{255, 255, 255, kHalf}};
        };
        const Array<Billboard, 4> billboards{billboard(80.0f, 30.0f), billboard(30.0f, 90.0f), billboard(130.0f, 25.0f), billboard(136.0f, 25.0f)};
        scene.scene.billboardGroups = {BillboardGroup{.billboards = {billboards.data(), billboards.size()}}};

        const PixelBuffer image = scene.Capture(backend);

        const float half = static_cast<float>(kHalf) / 255.0f;
        ExpectShare(image, 80, 30, half, "a particle before the sky");
        ExpectShare(image, 74, 24, half, "its upper left");
        ExpectShare(image, 80, 45, 0.0f, "below it");
        ExpectShare(image, 30, 90, 0.0f, "a particle behind the wall");
        ExpectShare(image, 133, 25, 1.0f, "two particles over each other add up");
        ExpectShare(image, 125, 90, static_cast<float>(kQuarter) / 255.0f, "the see-through mesh");
        ExpectShare(image, 25, 30, 0.0f, "a see-through mesh behind the wall");
        ExpectMotion(image, 80, 30, {}, "the share leaves the motion alone");
        ExpectMotion(image, 125, 90, {}, "the share leaves the motion alone");
    }

}  // namespace BECore::Tests::GpuMotion
