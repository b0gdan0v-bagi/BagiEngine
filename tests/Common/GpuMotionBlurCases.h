#pragma once

// The motion blur of Renderer3D's post chain on pixels. The tests of the GPU backends call these cases, so they expect the same pixels of each;
// every case takes a started backend with a back buffer of kWidth x kHeight. Quads face the camera at chosen view depths and are placed in pixels
// of the first camera. Every moment has a key and a time of its own, kStep apart unless a case says otherwise, and is compared with the same
// scene drawn without the blur, so the cases hold whatever the tonemap makes of a colour.

#include <BECore/Math/Mat4.h>
#include <BECore/Renderer/Render3D/MotionBlur.h>
#include <BECore/Renderer/Render3D/Renderer3D.h>
#include <BECore/Renderer/Render3D/Scene3D.h>
#include <Common/GpuDepthOfFieldCases.h>
#include <Common/GpuQuads.h>
#include <Common/LogRecorder.h>
#include <cmath>
#include <cstdint>
#include <gtest/gtest.h>

namespace BECore::Tests::GpuMotionBlur {

    using GpuDepthOfField::ExpectSameIn;
    using GpuDepthOfField::PixelRect;
    using GpuDepthOfField::Red;
    using GpuHdr::DrawsIntoFloatTargets;
    using GpuLdr::ColorAt;
    using GpuLdr::Distance;
    using GpuLdr::ExpectSamePicture;

    // High enough that the longest streak is several taps long
    inline constexpr uint32_t kWidth = 320;
    inline constexpr uint32_t kHeight = 240;

    inline constexpr float kNearDepth = 4.0f;
    inline constexpr float kFarDepth = 8.0f;
    inline constexpr double kStep = kMotionBlurReferenceInterval;
    inline constexpr float kPan = 16.0f;  ///< pixels on screen at kNearDepth: a half streak of 8 at a strength of 1
    /// A difference of this many levels from the sharp picture is a smeared pixel
    inline constexpr int kSeen = 4;
    /// The wall is lit a little unevenly, so where it moves under a gather its pixels may round to the next level
    inline constexpr int kUneven = 1;

    inline const Color kBlack{0, 0, 0, 255};
    inline constexpr uint8_t kBright = 230;
    inline constexpr uint8_t kDim = 40;

    inline constexpr PixelRect kWholePicture{0, 0, kWidth, kHeight};

    /// A quad by its centre and half sides, in pixels of the first camera
    struct Box {
        Vec2 center;
        Vec2 half;
        float depth = kNearDepth;
        float turn = 0.0f;  ///< radians, counter-clockwise on the screen
    };

    /// The pixels [left, right) x [top, bottom) as a box at @p depth
    inline Box BoxOf(float left, float top, float right, float bottom, float depth) {
        return {{(left + right) * 0.5f, (top + bottom) * 0.5f}, {(right - left) * 0.5f, (bottom - top) * 0.5f}, depth, 0.0f};
    }

    inline Mat4 ModelOf(const Box& box) {
        const float pixel = box.depth / static_cast<float>(kHeight);
        const Vec3 center{(box.center.x - static_cast<float>(kWidth) * 0.5f) * pixel, (static_cast<float>(kHeight) * 0.5f - box.center.y) * pixel, -box.depth};
        return Mat4::Translation(center) * Mat4::RotationZ(box.turn) * Mat4::Scale(Vec3{box.half.x * pixel, box.half.y * pixel, 1.0f});
    }

    /// Quads before a camera at the origin looking down -Z, the blurred moments drawn by one Renderer3D and the sharp pictures by another
    struct Scene {
        explicit Scene(IRenderer& backend) {
            if (IGpuDevice* device = backend.GetGpuDevice()) {
                quad = Mesh::Create(*device, QuadData(-1.0f, -1.0f, 1.0f, 1.0f, 0.0f), "quad"_intern);
            }
            EXPECT_TRUE(quad);
            // Half the picture's height at a distance is half that distance, so a pixel there is distance / kHeight wide
            scene.camera.fovYRadians = 2.0f * std::atan(0.5f);
            scene.camera.position = Vec3{0.0f, 0.0f, 0.0f};
            scene.camera.target = Vec3{0.0f, 0.0f, -1.0f};
            scene.camera.nearPlane = 0.5f;
            scene.camera.farPlane = 100.0f;
            scene.light.direction = Vec3{0.0f, 0.0f, -1.0f};
            scene.ambient.intensity = 0.0f;
            scene.post.tonemap = Tonemap::Aces;
            scene.post.motionBlur = MotionBlurSettings{1.0f, kMaxMotionBlurLength};
        }

        /// The index of the added instance
        size_t Add(const Box& box, uint8_t grey, uint64_t motionId = 0) {
            MeshInstance instance{quad.Get(), Material{{}, Color{grey, grey, grey, 255}}, ModelOf(box)};
            instance.motionId = motionId;
            scene.instances.push_back(instance);
            return scene.instances.size() - 1;
        }

        void Move(size_t index, const Box& box) {
            scene.instances[index].model = ModelOf(box);
        }

        /// The camera moved to the right and up by so many pixels of kNearDepth: what is there appears that far to the left and lower
        void LookFrom(float right, float up = 0.0f) {
            const float pixel = kNearDepth / static_cast<float>(kHeight);
            scene.camera.position = Vec3{right * pixel, up * pixel, 0.0f};
            scene.camera.target = scene.camera.position + Vec3{0.0f, 0.0f, -1.0f};
        }

        PixelBuffer Capture(IRenderer& backend, Renderer3D& renderer3D) {
            const LogRecorder log;
            PixelBuffer image = CaptureFrame(backend, kBlack, [&] {
                PassDesc pass;
                pass.colorLoadOp = PassLoadOp::Load;
                const std::expected<void, String> drawn = renderer3D.Render(backend, scene, pass);
                EXPECT_TRUE(drawn.has_value()) << drawn.error().c_str();
            });
            LogEvent::Flush();
            EXPECT_EQ(log.Count(LogLevel::Error, {}) + log.Count(LogLevel::Warning, {}), 0u);
            return image;
        }

        /// The moment @p key at the time @p seconds, blurred as the scene's settings say
        PixelBuffer Moment(IRenderer& backend, uint64_t key, double seconds) {
            scene.temporal.frame = key;
            scene.temporal.seconds = seconds;
            return Capture(backend, blurred);
        }

        /// The scene as it stands without the blur
        PixelBuffer Sharp(IRenderer& backend) {
            const MotionBlurSettings settings = scene.post.motionBlur;
            scene.post.motionBlur = {};
            PixelBuffer image = Capture(backend, sharp);
            scene.post.motionBlur = settings;
            return image;
        }

        Scene3D scene;
        IntrusivePtr<Mesh> quad;
        Renderer3D blurred;
        Renderer3D sharp;
    };

    /// A bright square of 120 pixels, from (100, 60), before a dim wall
    inline void AddSquare(Scene& scene) {
        scene.Add(BoxOf(-100.0f, -100.0f, 420.0f, 340.0f, kFarDepth), kDim);
        scene.Add(BoxOf(100.0f, 60.0f, 220.0f, 180.0f, kNearDepth), kBright);
    }

    /// The pixels of the row @p y from @p left to @p right that the two pictures tell apart
    inline int Smeared(const PixelBuffer& got, const PixelBuffer& sharp, uint32_t y, uint32_t left, uint32_t right) {
        int count = 0;
        for (uint32_t x = left; x < right; ++x) {
            count += Distance(ColorAt(got, {x, y}), ColorAt(sharp, {x, y})) > kSeen ? 1 : 0;
        }
        return count;
    }

    /// How wide the square's left edge is after a pan of @p pan pixels in @p seconds: the smeared pixels of a row, averaged over rows, since the
    /// taps of neighbouring pixels lie differently
    inline float EdgeWidth(IRenderer& backend, const MotionBlurSettings& settings, float pan, double seconds = kStep) {
        Scene scene(backend);
        AddSquare(scene);
        scene.scene.post.motionBlur = settings;
        scene.Moment(backend, 1, 0.0);
        scene.LookFrom(pan);
        const PixelBuffer moved = scene.Moment(backend, 2, seconds);
        const PixelBuffer sharp = scene.Sharp(backend);

        const uint32_t edge = static_cast<uint32_t>(100.0f - pan);
        int count = 0;
        constexpr uint32_t kFirstRow = 90;
        constexpr uint32_t kRows = 60;
        for (uint32_t y = kFirstRow; y < kFirstRow + kRows; ++y) {
            count += Smeared(moved, sharp, y, edge - 30, edge + 30);
        }
        return static_cast<float>(count) / static_cast<float>(kRows);
    }

    /// A panning camera smears the edges across the motion over about the streak and leaves the edges along it, and what is far from any edge,
    /// as they were
    inline void ExpectAPanToSmearTheEdgesAcrossItOnly(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        Scene scene(backend);
        AddSquare(scene);
        scene.Moment(backend, 1, 0.0);
        scene.LookFrom(kPan);
        const PixelBuffer moved = scene.Moment(backend, 2, kStep);
        const PixelBuffer sharp = scene.Sharp(backend);

        // The square is at x 84 to 204 now
        for (uint32_t y = 100; y < 140; ++y) {
            SCOPED_TRACE(::testing::Message() << "row " << y);
            EXPECT_GT(Red(moved, 80, y), Red(sharp, 80, y) + 15) << "outside the left edge";
            EXPECT_LT(Red(moved, 87, y), Red(sharp, 87, y) - 5) << "inside the left edge";
            EXPECT_GT(Red(moved, 207, y), Red(sharp, 207, y) + 15) << "outside the right edge";
        }
        const float width = EdgeWidth(backend, scene.scene.post.motionBlur, kPan);
        EXPECT_GT(width, 0.65f * kPan);
        EXPECT_LT(width, 1.15f * kPan);
        ExpectSameIn(moved, sharp, {0, 0, 74, kHeight}, kUneven, "left of the left edge's streak");
        ExpectSameIn(moved, sharp, {94, 0, 194, kHeight}, kUneven, "between the streaks, the edges along the motion included");
        ExpectSameIn(moved, sharp, {214, 0, kWidth, kHeight}, kUneven, "right of the right edge's streak");
    }

    /// The camera moves along one diagonal of the picture: of a diamond the two sides along it stay sharp and the two across it smear, so neither
    /// axis of a motion is turned round
    inline void ExpectADiagonalPanToSmearTheSidesAcrossItOnly(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        constexpr float kShift = 12.0f;
        Scene scene(backend);
        scene.Add(BoxOf(-100.0f, -100.0f, 420.0f, 340.0f, kFarDepth), kDim);
        // After the pan its middle is at (160, 120): the camera goes right and up, so the diamond goes left and down
        scene.Add({{160.0f + kShift, 120.0f - kShift}, {40.0f, 40.0f}, kNearDepth, 0.7853982f}, kBright);
        scene.Moment(backend, 1, 0.0);
        scene.LookFrom(kShift, kShift);
        const PixelBuffer moved = scene.Moment(backend, 2, kStep);
        const PixelBuffer sharp = scene.Sharp(backend);

        // The smeared pixels of the 16 x 16 around the middle of a side, which are 40 pixels from the diamond's middle, at 28 along each axis
        const auto around = [&](uint32_t x, uint32_t y) {
            int count = 0;
            for (uint32_t row = y - 8; row < y + 8; ++row) {
                count += Smeared(moved, sharp, row, x - 8, x + 8);
            }
            return count;
        };
        // A tap on the border of two pixels may round off the diagonal, so a stray pixel of a side along the motion may differ
        EXPECT_LE(around(132, 92), 2) << "the upper left side, along the motion";
        EXPECT_LE(around(188, 148), 2) << "the lower right side, along the motion";
        EXPECT_GT(around(188, 92), 64) << "the upper right side, across the motion";
        EXPECT_GT(around(132, 148), 64) << "the lower left side, across the motion";
    }

    /// Half the shutter's share makes a streak half as long
    inline void ExpectTheStrengthToSetTheLengthOfTheStreak(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        const float whole = EdgeWidth(backend, {1.0f, kMaxMotionBlurLength}, kPan);
        const float half = EdgeWidth(backend, {0.5f, kMaxMotionBlurLength}, kPan);
        EXPECT_GT(half, 0.35f * whole);
        EXPECT_LT(half, 0.65f * whole);
    }

    /// A fast pan smears no further than maxLength says
    inline void ExpectTheLongestStreakToCapIt(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        constexpr float kFast = 48.0f;
        // 12 and 24 pixels of the 240
        const float capped = EdgeWidth(backend, {1.0f, 0.05f}, kFast);
        const float longest = EdgeWidth(backend, {1.0f, kMaxMotionBlurLength}, kFast);
        EXPECT_GT(capped, 6.0f);
        EXPECT_LT(capped, 13.0f);
        EXPECT_GT(longest, 14.0f);
        EXPECT_LT(longest, 26.0f);
    }

    /// The same speed on screen gives the same streak at twice the frame rate
    inline void ExpectHalfTheStepInHalfTheTimeToGiveTheSameStreak(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        const auto picture = [&backend](float from, double seconds) {
            Scene scene(backend);
            AddSquare(scene);
            scene.LookFrom(from);
            scene.Moment(backend, 1, 0.0);
            scene.LookFrom(kPan);
            return scene.Moment(backend, 2, seconds);
        };
        const PixelBuffer slow = picture(0.0f, kStep);
        const PixelBuffer fast = picture(kPan * 0.5f, kStep * 0.5);
        ExpectSamePicture(fast, slow, 1, "half the step in half the time");
    }

    /// A striped quad that moves with the camera keeps its bytes and leaves no ghost of itself in the background that moves behind it
    inline void ExpectWhatMovesWithTheCameraToStaySharp(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        Scene scene(backend);
        scene.Add(BoxOf(-100.0f, -100.0f, 420.0f, 340.0f, kFarDepth), kDim);
        // A patch of the background shows that the blur is on; it is at x 240 to 280 before the pan
        scene.Add(BoxOf(240.0f, 40.0f, 280.0f, 80.0f, kFarDepth - 0.1f), kBright);
        constexpr uint32_t kStripes = 8;
        Array<size_t, kStripes> stripes;
        const auto stripe = [](uint32_t index, float right) {
            const float left = 60.0f + static_cast<float>(index) * 8.0f + right;
            return BoxOf(left, 90.0f, left + 8.0f, 150.0f, kNearDepth);
        };
        for (uint32_t i = 0; i < kStripes; ++i) {
            stripes[i] = scene.Add(stripe(i, 0.0f), i % 2 == 0 ? kBright : uint8_t{90}, i + 1);
        }
        scene.Moment(backend, 1, 0.0);
        scene.LookFrom(kPan);
        for (uint32_t i = 0; i < kStripes; ++i) {
            scene.Move(stripes[i], stripe(i, kPan));
        }
        const PixelBuffer moved = scene.Moment(backend, 2, kStep);
        const PixelBuffer sharp = scene.Sharp(backend);

        // The wall is twice as far, so it went half as far: the patch is at x 232 to 272
        EXPECT_GT(Smeared(moved, sharp, 60, 222, 242), 4) << "the background smears";
        ExpectSameIn(moved, sharp, {60, 90, 124, 150}, 0, "the quad that moves with the camera");
        ExpectSameIn(moved, sharp, {0, 0, 220, kHeight}, kUneven, "no ghost of it around");
    }

    /// A bar that moves over a still striped background reaches past its outline, keeps its middle and leaves what is beyond its streak, where it
    /// was before included, byte for byte
    inline void ExpectAMovingBarToReachPastItsOutline(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        Scene scene(backend);
        for (uint32_t x = 0; x < kWidth; x += 16) {
            const float left = static_cast<float>(x);
            scene.Add(BoxOf(left, 0.0f, left + 16.0f, static_cast<float>(kHeight), kFarDepth), (x / 16) % 2 == 0 ? kDim : uint8_t{90});
        }
        const size_t bar = scene.Add(BoxOf(140.0f, 40.0f, 164.0f, 200.0f, kNearDepth), 255, 1);
        scene.Moment(backend, 1, 0.0);
        scene.Move(bar, BoxOf(156.0f, 40.0f, 180.0f, 200.0f, kNearDepth));
        const PixelBuffer moved = scene.Moment(backend, 2, kStep);
        const PixelBuffer sharp = scene.Sharp(backend);

        for (uint32_t y = 100; y < 140; ++y) {
            SCOPED_TRACE(::testing::Message() << "row " << y);
            EXPECT_GT(Red(moved, 182, y), Red(sharp, 182, y) + 15) << "ahead of the bar";
            EXPECT_GT(Red(moved, 153, y), Red(sharp, 153, y) + 15) << "behind the bar";
            EXPECT_LT(Red(moved, 157, y), Red(sharp, 157, y) - 5) << "its own edge";
        }
        ExpectSameIn(moved, sharp, {166, 60, 170, 180}, 0, "the middle of the bar");
        ExpectSameIn(moved, sharp, {0, 0, 146, kHeight}, 0, "left of the streak, where the bar was included");
        ExpectSameIn(moved, sharp, {190, 0, kWidth, kHeight}, 0, "right of the streak");
        ExpectSameIn(moved, sharp, {0, 0, kWidth, 38}, 0, "above the bar");
        ExpectSameIn(moved, sharp, {0, 202, kWidth, kHeight}, 0, "below the bar");
    }

    /// A cross that turns smears its arms and keeps what is at its hub
    inline void ExpectASpinningCrossToSmearItsArmsAndKeepItsHub(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        const auto arm = [](float halfAcross, float halfUp, float turn) { return Box{{160.0f, 120.0f}, {halfAcross, halfUp}, kNearDepth, turn}; };
        // A dark mark over the hub, a little nearer than the arms
        const auto mark = [](float turn) { return Box{{160.0f, 120.0f}, {2.5f, 2.5f}, kNearDepth - 0.01f, turn}; };
        constexpr float kBefore = 0.1f;
        constexpr float kAfter = 0.3f;
        Scene scene(backend);
        scene.Add(BoxOf(-100.0f, -100.0f, 420.0f, 340.0f, kFarDepth), kDim);
        const size_t across = scene.Add(arm(60.0f, 4.0f, kBefore), kBright, 1);
        const size_t upright = scene.Add(arm(4.0f, 60.0f, kBefore), kBright, 2);
        const size_t hub = scene.Add(mark(kBefore), kDim, 3);
        scene.Moment(backend, 1, 0.0);
        scene.Move(across, arm(60.0f, 4.0f, kAfter));
        scene.Move(upright, arm(4.0f, 60.0f, kAfter));
        scene.Move(hub, mark(kAfter));
        const PixelBuffer moved = scene.Moment(backend, 2, kStep);
        const PixelBuffer sharp = scene.Sharp(backend);

        // At 50 pixels from the hub an arm went 10 pixels, so its streak reaches past both its sides
        for (uint32_t i = 0; i < 4; ++i) {
            const float angle = kAfter + static_cast<float>(i) * 1.5707964f;
            const Vec2 along{std::cos(angle), -std::sin(angle)};  // on the screen, y down
            const Vec2 beside{-along.y, along.x};
            for (const float offset : {-6.0f, 6.0f}) {
                SCOPED_TRACE(::testing::Message() << "arm " << i << ", " << offset << " beside its middle");
                const auto x = static_cast<uint32_t>(160.0f + along.x * 50.0f + beside.x * offset);
                const auto y = static_cast<uint32_t>(120.0f + along.y * 50.0f + beside.y * offset);
                EXPECT_GT(Red(moved, x, y), Red(sharp, x, y) + 15);
            }
        }
        ExpectSameIn(moved, sharp, {155, 115, 165, 125}, 0, "the hub");
        ExpectSameIn(moved, sharp, {0, 0, 70, kHeight}, 0, "far left of the cross");
        ExpectSameIn(moved, sharp, {250, 0, kWidth, kHeight}, 0, "far right of the cross");
    }

    /// The first picture, a moment in which nothing moved and the first one after a cut have the bytes of the picture without the blur
    inline void ExpectAStillSceneTheFirstPictureAndACutToBeSharp(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        Scene scene(backend);
        AddSquare(scene);

        const PixelBuffer first = scene.Moment(backend, 1, 0.0);
        ExpectSamePicture(first, scene.Sharp(backend), 0, "the first picture");
        const PixelBuffer still = scene.Moment(backend, 2, kStep);
        ExpectSamePicture(still, first, 0, "a still scene");

        scene.LookFrom(kPan);
        scene.scene.temporal.cut = 1;
        const PixelBuffer cut = scene.Moment(backend, 3, 2.0 * kStep);
        ExpectSamePicture(cut, scene.Sharp(backend), 0, "the first picture after a cut");

        scene.LookFrom(2.0f * kPan);
        const PixelBuffer moved = scene.Moment(backend, 4, 3.0 * kStep);
        EXPECT_GT(Smeared(moved, scene.Sharp(backend), 120, 50, 90), 4) << "the blur is on again";
    }

    /// One moment drawn twice has the same bytes
    inline void ExpectOneMomentDrawnTwiceToHaveTheSameBytes(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        Scene scene(backend);
        AddSquare(scene);
        scene.Moment(backend, 1, 0.0);
        scene.LookFrom(kPan);
        const PixelBuffer once = scene.Moment(backend, 2, kStep);
        const PixelBuffer again = scene.Moment(backend, 2, kStep);
        EXPECT_GT(Smeared(once, scene.Sharp(backend), 120, 60, 110), 4);
        ExpectSamePicture(again, once, 0, "the moment drawn again");
    }

    /// With the 3D picture drawn at half the size the streak is as long on the screen
    inline void ExpectAScaledPictureToSmearAsFar(IRenderer& backend) {
        ASSERT_TRUE(DrawsIntoFloatTargets(backend));
        Scene scene(backend);
        AddSquare(scene);
        scene.scene.renderScale = 0.5f;
        scene.Moment(backend, 1, 0.0);
        scene.LookFrom(kPan);
        const PixelBuffer moved = scene.Moment(backend, 2, kStep);
        const PixelBuffer sharp = scene.Sharp(backend);

        const int width = Smeared(moved, sharp, 120, 60, 110);
        EXPECT_GE(width, 10);
        EXPECT_LE(width, 22);
        ExpectSameIn(moved, sharp, {0, 0, 70, kHeight}, kUneven, "left of the streak");
        ExpectSameIn(moved, sharp, {100, 0, 188, kHeight}, kUneven, "between the streaks");
    }

}  // namespace BECore::Tests::GpuMotionBlur
