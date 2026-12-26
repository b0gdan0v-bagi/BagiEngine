#include <BECore/Math/Mat4.h>
#include <BECore/Renderer/IRenderTarget.h>
#include <BECore/Renderer/Render3D/Mesh.h>
#include <BECore/Renderer/Render3D/MeshData.h>
#include <BECore/Renderer/Render3D/MotionVectors.h>
#include <BECore/Renderer/Render3D/Renderer3D.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <BECore/Renderer/Render3D/SceneDepth.h>
#include <Common/LogRecorder.h>
#include <Common/RecordingGpuDevice.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <cmath>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr float kAspect = 1.6f;
        constexpr float kNear = 0.5f;
        constexpr float kFar = 50.0f;
        constexpr float kTolerance = 1e-5f;

        /// A camera at @p position that looks along -Z, turned about Y by @p turn (positive is to the right)
        CameraView LookingAhead(const Vec3& position = {}, float turn = 0.0f) {
            Camera3D camera;
            camera.position = position;
            camera.target = position + Vec3{std::sin(turn), 0.0f, -std::cos(turn)};
            camera.nearPlane = kNear;
            camera.farPlane = kFar;
            return CameraView{camera, kAspect};
        }

        float TanHalfFov(const CameraView& view) {
            return std::tan(view.camera.fovYRadians * 0.5f);
        }

        void ExpectMotion(const Vec2& actual, const Vec2& expected, float tolerance = kTolerance) {
            EXPECT_NEAR(actual.x, expected.x, tolerance);
            EXPECT_NEAR(actual.y, expected.y, tolerance);
        }

        /// What the camera motion shader computes for the pixel that shows @p point to @p current
        Vec2 ShaderMotion(const CameraView& current, const CameraView& previous, const Vec3& point) {
            const Vec4 clip = current.ViewProjection() * Vec4(point, 1.0f);
            const Vec2 uv = UvOfClip(clip);
            const SceneDepth scene{nullptr, current.camera.nearPlane, current.camera.farPlane, TanHalfFov(current), current.aspect};
            const Vec3 view = ViewPosition(uv, clip.z / clip.w, scene);
            return MotionFrom(uv, PreviousFromView(current, previous) * Vec4(view, 1.0f));
        }

    }  // namespace

    TEST(MotionVectorsTest, AStillCameraMovesNothing) {
        const CameraView view = LookingAhead({3.0f, 2.0f, 1.0f}, 0.4f);
        const Vec3 point{5.0f, 1.0f, -6.0f};

        ExpectMotion(PointMotion(view, view, point, point), {});
        ExpectMotion(SkyMotion(view, view, {0.3f, 0.1f, -1.0f}), {});
        ExpectMotion(ShaderMotion(view, view, point), {});
    }

    TEST(MotionVectorsTest, ATurnToTheRightMovesWhatIsAheadToTheLeftWhateverItsDistance) {
        constexpr float kTurn = 0.1f;
        const CameraView before = LookingAhead();
        const CameraView after = LookingAhead({}, kTurn);
        const Vec2 expected{-std::tan(kTurn) / (2.0f * TanHalfFov(before) * kAspect), 0.0f};

        ExpectMotion(PointMotion(after, before, {0.0f, 0.0f, -2.0f}, {0.0f, 0.0f, -2.0f}), expected);
        ExpectMotion(PointMotion(after, before, {0.0f, 0.0f, -40.0f}, {0.0f, 0.0f, -40.0f}), expected);
        ExpectMotion(SkyMotion(after, before, {0.0f, 0.0f, -1.0f}), expected);
    }

    TEST(MotionVectorsTest, AStepMovesByTheDistanceAndLeavesTheSkyStill) {
        constexpr float kStep = 0.5f;
        constexpr float kDepth = 4.0f;
        const CameraView before = LookingAhead();
        const CameraView right = LookingAhead({kStep, 0.0f, 0.0f});
        const CameraView up = LookingAhead({0.0f, kStep, 0.0f});
        const Vec3 point{0.0f, 0.0f, -kDepth};
        const float height = 2.0f * TanHalfFov(before) * kDepth;

        // What a camera that went right sees moved to the left; what one that went up sees moved down, which is the growing v
        ExpectMotion(PointMotion(right, before, point, point), {-kStep / (height * kAspect), 0.0f});
        ExpectMotion(PointMotion(up, before, point, point), {0.0f, kStep / height});
        ExpectMotion(SkyMotion(right, before, {0.0f, 0.0f, -1.0f}), {});
    }

    TEST(MotionVectorsTest, APointThatMovedHasTheMotionOfItsWay) {
        const CameraView view = LookingAhead();
        const float width = 2.0f * TanHalfFov(view) * kAspect * 8.0f;

        ExpectMotion(PointMotion(view, view, {1.0f, 0.0f, -8.0f}, {0.0f, 0.0f, -8.0f}), {1.0f / width, 0.0f});
    }

    TEST(MotionVectorsTest, TheReprojectionOfADepthAgreesWithTheMotionOfThePoint) {
        const CameraView before = LookingAhead({1.0f, 0.5f, 0.2f}, 0.15f);
        const CameraView after = LookingAhead({1.4f, 0.3f, -0.1f}, -0.05f);

        for (const Vec3& point : {Vec3{1.0f, 0.0f, -3.0f}, Vec3{-2.0f, 2.0f, -9.0f}, Vec3{4.0f, -3.0f, -20.0f}}) {
            ExpectMotion(ShaderMotion(after, before, point), PointMotion(after, before, point, point), 1e-4f);
        }
    }

    TEST(MotionVectorsTest, FarFromTheOriginTheReprojectionKeepsItsPrecision) {
        constexpr float kAway = 100000.0f;
        constexpr float kStep = 0.5f;
        constexpr float kDepth = 4.0f;
        const CameraView before = LookingAhead({kAway, 0.0f, 0.0f});
        const CameraView after = LookingAhead({kAway + kStep, 0.0f, 0.0f});
        const Vec3 view{0.0f, 0.0f, -kDepth};

        const Vec2 motion = MotionFrom({0.5f, 0.5f}, PreviousFromView(after, before) * Vec4(view, 1.0f));

        ExpectMotion(motion, {-kStep / (2.0f * TanHalfFov(before) * kDepth * kAspect), 0.0f});
    }

    TEST(MotionVectorsTest, WhatWasBehindThePreviousCameraPointsOffThePicture) {
        const CameraView before = LookingAhead();
        const CameraView after = LookingAhead({0.0f, 0.0f, 10.0f});
        const Vec3 point{0.0f, 0.0f, 3.0f};

        const Vec2 motion = PointMotion(after, before, point, point);

        EXPECT_EQ(motion.x, kOffPictureMotion);
        EXPECT_EQ(motion.y, kOffPictureMotion);
    }

    TEST(MotionVectorsTest, ANewMomentTakesWhatWasDrawnLastAndARepeatedOneKeepsWhatItHad) {
        TemporalState state;
        const auto camera = [](float x) { return LookingAhead({x, 0.0f, 0.0f}); };
        const auto at = [](const CameraView& view) { return view.camera.position.x; };

        EXPECT_EQ(state.Advance({.frame = 1}, camera(1.0f)), TemporalStep::Drop);
        EXPECT_EQ(at(state.Previous()), 1.0f);
        // Drawn again after a drop there is still no moment before
        EXPECT_EQ(state.Advance({.frame = 1}, camera(2.0f)), TemporalStep::Repeat);
        EXPECT_EQ(at(state.Previous()), 2.0f);
        EXPECT_EQ(state.Advance({.frame = 2}, camera(3.0f)), TemporalStep::Commit);
        EXPECT_EQ(at(state.Previous()), 2.0f);
        EXPECT_EQ(state.Advance({.frame = 2}, camera(4.0f)), TemporalStep::Repeat);
        EXPECT_EQ(at(state.Previous()), 2.0f);
        // A key may go back: any other key is another moment
        EXPECT_EQ(state.Advance({.frame = 1}, camera(5.0f)), TemporalStep::Commit);
        EXPECT_EQ(at(state.Previous()), 4.0f);
        EXPECT_EQ(state.Advance({.frame = 1, .counted = true}, camera(6.0f)), TemporalStep::Commit);
    }

    TEST(MotionVectorsTest, AnotherCutOrSizeOrADropForgetsThePreviousMoment) {
        const CameraView view = LookingAhead();
        TemporalState state;
        state.Advance({.frame = 1, .width = 100, .height = 50}, view);

        EXPECT_EQ(state.Advance({.frame = 2, .cut = 1, .width = 100, .height = 50}, view), TemporalStep::Drop);
        EXPECT_EQ(state.Advance({.frame = 3, .cut = 1, .width = 101, .height = 50}, view), TemporalStep::Drop);
        EXPECT_EQ(state.Advance({.frame = 4, .cut = 1, .width = 101, .height = 51}, view), TemporalStep::Drop);
        state.Drop();
        EXPECT_EQ(state.Advance({.frame = 5, .cut = 1, .width = 101, .height = 51}, view), TemporalStep::Drop);
    }

    TEST(MotionVectorsTest, TheIntervalIsBetweenTheTimesOfTheTwoMomentsAndARepeatedOneKeepsItsFirst) {
        TemporalState state;
        const CameraView view = LookingAhead();

        state.Advance({.frame = 1, .seconds = 5.0}, view);
        EXPECT_EQ(state.Interval(), 0.0f) << "no previous moment";
        state.Advance({.frame = 2, .seconds = 5.25}, view);
        EXPECT_EQ(state.Interval(), 0.25f);
        state.Advance({.frame = 2, .seconds = 9.0}, view);
        EXPECT_EQ(state.Interval(), 0.25f);
        state.Advance({.frame = 3, .seconds = 5.75}, view);
        EXPECT_EQ(state.Interval(), 0.5f);
        state.Advance({.frame = 4}, view);
        EXPECT_EQ(state.Interval(), 0.0f) << "a moment without a time";
        state.Advance({.frame = 5, .seconds = 6.0}, view);
        EXPECT_EQ(state.Interval(), 0.0f) << "the previous one had none";
        state.Advance({.frame = 6, .cut = 1, .seconds = 7.0}, view);
        EXPECT_EQ(state.Interval(), 0.0f) << "a drop";
    }

    TEST(MotionVectorsTest, AnOriginShiftIsNoMotion) {
        const Vec3 offset{1000.0f, 0.0f, -500.0f};
        TemporalState state;
        state.Advance({.frame = 1}, LookingAhead(offset + Vec3{1.0f, 0.0f, 0.0f}));
        state.ShiftOrigin(offset);
        state.Advance({.frame = 2}, LookingAhead({1.0f, 0.0f, 0.0f}));

        EXPECT_EQ(state.Previous().camera.position, state.Current().camera.position);
        EXPECT_EQ(state.Previous().camera.target, state.Current().camera.target);
    }

    TEST(MotionVectorsTest, TheWindIsThatOfThePreviousMomentAndAnOriginShiftLeavesEachPlantWhereItWas) {
        const Vec3 offset{731.0f, 0.0f, -247.0f};
        const Vec4 root{3.0f, 0.0f, 5.0f, 0.3f};
        const Vec4 shifted{root.x - offset.x, root.y, root.z - offset.z, root.w};
        constexpr float kBend = 0.05f;
        constexpr float kTop = 2.0f;
        const WindConstants wind = MakeWindConstants(Wind3D{.yawRadians = 0.6f, .strength = 1.5f, .gusts = 0.8f, .time = 2.0});
        TemporalState state;
        state.Advance({.frame = 1}, LookingAhead(), wind);
        state.Advance({.frame = 2}, LookingAhead(), MakeWindConstants(Wind3D{.yawRadians = 0.6f, .strength = 1.5f, .gusts = 0.8f, .time = 2.5}));
        EXPECT_EQ(state.PreviousWind().windPhase, wind.windPhase);

        state.ShiftOrigin(offset);

        ExpectMotion(WindOffset(state.PreviousWind(), shifted, kBend, kTop), WindOffset(wind, root, kBend, kTop), 1e-3f);
    }

    namespace {

        constexpr uint32_t kOutputWidth = 320;
        constexpr uint32_t kOutputHeight = 200;
        constexpr float kOutputAspect = static_cast<float>(kOutputWidth) / static_cast<float>(kOutputHeight);

        /// A recording renderer with a device, and a scene of one cube under a tonemap
        struct MotionFixture {
            MotionFixture() : device(New<RecordingGpuDevice>()) {
                renderer.width = static_cast<float>(kOutputWidth);
                renderer.height = static_cast<float>(kOutputHeight);
                renderer.SetGpuDevice(device);
                cube = Mesh::Create(*device, MakeUnitCube(), "cube"_intern);
                scene.instances.push_back(MeshInstance{cube.Get(), Material{}, Mat4::Identity()});
                scene.post.tonemap = Tonemap::Aces;
            }

            /// Records one picture alone, so that the commands and draws are those of it
            void Render() {
                device->commands.clear();
                device->draws.clear();
                const std::expected<void, String> drawn = renderer3D.Render(renderer, scene, PassDesc{});
                EXPECT_TRUE(drawn.has_value()) << (drawn ? "" : drawn.error().c_str());
                EXPECT_TRUE(device->errors.empty()) << device->errors.front().c_str();
            }

            [[nodiscard]] Vector<PoolString> Shaders() const {
                Vector<PoolString> shaders;
                for (const RecordedDraw& draw : device->draws) {
                    shaders.push_back(draw.pipeline->GetDesc().shader);
                }
                return shaders;
            }

            /// The draw of @p shader of the last picture, or null
            [[nodiscard]] const RecordedDraw* FindDraw(PoolString shader) const {
                for (const RecordedDraw& draw : device->draws) {
                    if (draw.pipeline->GetDesc().shader == shader) {
                        return &draw;
                    }
                }
                return nullptr;
            }

            /// What the last picture reprojected its camera's motion with
            [[nodiscard]] Mat4 Reprojection() const {
                return Require(FindDraw(ShaderIds::cameraMotion)).ConstantsAs<CameraMotionConstants>(ConstantsSlot::Frame).previousFromView;
            }

            /// Reprojection() of a picture of @p current that follows a moment of @p previous
            [[nodiscard]] static Mat4 Expected(const Camera3D& current, const Camera3D& previous) {
                return PreviousFromView({current, kOutputAspect}, {previous, kOutputAspect});
            }

            RecordingRenderer renderer;
            IntrusivePtr<RecordingGpuDevice> device;
            IntrusivePtr<Mesh> cube;
            Scene3D scene;
            Renderer3D renderer3D;
        };

        Camera3D CameraAt(float x) {
            Camera3D camera;
            camera.position = {x, 0.0f, 5.0f};
            return camera;
        }

    }  // namespace

    TEST(MotionPassTest, TheViewRecordsTheMotionPassAfterTheLitOneAndShowsIt) {
        MotionFixture f;
        f.scene.post.view = PostView::Motion;

        f.Render();

        EXPECT_EQ(f.Shaders(), (Vector<PoolString>{ShaderIds::lit3DInstanced, ShaderIds::cameraMotion, ShaderIds::sceneMotionView}));
        const auto passes = f.device->CommandsOf(GpuCommandKind::BeginPass);
        ASSERT_EQ(passes.size(), 3u);
        const PassDesc& lit = passes[0]->pass;
        const PassDesc& motion = passes[1]->pass;
        ASSERT_NE(motion.target, nullptr);
        EXPECT_EQ(motion.target->GetColorFormat(), ColorFormat::Rgba16Float);
        EXPECT_EQ(motion.target->GetWidth(), kOutputWidth);
        EXPECT_EQ(motion.target->GetHeight(), kOutputHeight);
        EXPECT_FALSE(motion.depth.has_value());
        const RecordedDraw& camera = f.device->draws[1];
        ASSERT_TRUE(lit.depth.has_value());
        EXPECT_EQ(camera.depthTextures[0], lit.depth->texture);
        const CameraMotionConstants constants = camera.ConstantsAs<CameraMotionConstants>(ConstantsSlot::Frame);
        EXPECT_EQ(constants.camera.nearPlane, f.scene.camera.nearPlane);
        EXPECT_EQ(constants.camera.farPlane, f.scene.camera.farPlane);
        EXPECT_FLOAT_EQ(constants.camera.aspect, kOutputAspect);
        EXPECT_FLOAT_EQ(constants.camera.texelSize.y, 1.0f / static_cast<float>(kOutputHeight));
        const RecordedDraw& view = f.device->draws[2];
        EXPECT_EQ(view.targetTextures[0], motion.target);
        EXPECT_EQ(view.ConstantsAs<MotionViewConstants>(ConstantsSlot::Frame).scale, kMotionViewScale);
        EXPECT_EQ(passes[2]->pass.target, nullptr);
    }

    TEST(MotionPassTest, ARepeatedKeyKeepsThePreviousCameraAndANewOneTakesTheLast) {
        MotionFixture f;
        f.scene.post.view = PostView::Motion;
        const auto picture = [&f](uint64_t key, float x) {
            f.scene.temporal.frame = key;
            f.scene.camera = CameraAt(x);
            f.Render();
            return f.Reprojection();
        };

        EXPECT_EQ(picture(1, 0.0f), MotionFixture::Expected(CameraAt(0.0f), CameraAt(0.0f)));
        EXPECT_EQ(picture(2, 1.0f), MotionFixture::Expected(CameraAt(1.0f), CameraAt(0.0f)));
        EXPECT_EQ(picture(2, 2.0f), MotionFixture::Expected(CameraAt(2.0f), CameraAt(0.0f)));
        EXPECT_EQ(picture(3, 3.0f), MotionFixture::Expected(CameraAt(3.0f), CameraAt(2.0f)));
        f.scene.temporal.cut = 1;
        EXPECT_EQ(picture(4, 4.0f), MotionFixture::Expected(CameraAt(4.0f), CameraAt(4.0f)));
        f.scene.renderScale = 0.5f;
        EXPECT_EQ(picture(5, 5.0f), MotionFixture::Expected(CameraAt(5.0f), CameraAt(5.0f)));
    }

    TEST(MotionPassTest, WithoutAGivenKeyEveryPictureIsANewMoment) {
        MotionFixture f;
        f.scene.post.view = PostView::Motion;
        f.scene.camera = CameraAt(0.0f);
        f.Render();
        f.scene.camera = CameraAt(1.0f);
        f.Render();
        f.scene.camera = CameraAt(2.0f);
        f.Render();

        EXPECT_EQ(f.Reprojection(), MotionFixture::Expected(CameraAt(2.0f), CameraAt(1.0f)));
    }

    TEST(MotionPassTest, APictureWithNothingToDrawAndOneThatNeedsNoMotionForgetThePreviousMoment) {
        MotionFixture f;
        f.scene.post.view = PostView::Motion;
        f.scene.camera = CameraAt(0.0f);
        f.Render();

        const Vector<MeshInstance> instances = f.scene.instances;
        f.scene.instances.clear();
        f.Render();
        f.scene.instances = instances;
        f.scene.camera = CameraAt(1.0f);
        f.Render();
        EXPECT_EQ(f.Reprojection(), MotionFixture::Expected(CameraAt(1.0f), CameraAt(1.0f)));

        f.scene.post.view = PostView::Picture;
        f.Render();
        f.scene.post.view = PostView::Motion;
        f.scene.camera = CameraAt(2.0f);
        f.Render();
        EXPECT_EQ(f.Reprojection(), MotionFixture::Expected(CameraAt(2.0f), CameraAt(2.0f)));
    }

    TEST(MotionPassTest, AnOriginShiftKeepsThePreviousCameraInTheNewPlaces) {
        const Vec3 offset{64.0f, 0.0f, 0.0f};
        MotionFixture f;
        f.scene.post.view = PostView::Motion;
        f.scene.camera = CameraAt(65.0f);
        f.scene.camera.target = offset;
        f.Render();

        f.renderer3D.ShiftOrigin(offset);
        f.scene.camera = CameraAt(1.0f);
        f.Render();

        EXPECT_EQ(f.Reprojection(), MotionFixture::Expected(CameraAt(1.0f), CameraAt(1.0f)));
    }

    TEST(MotionPassTest, TemporalAntiAliasingAsksForTheMotionAndOffRecordsWhatItDidWithoutIt) {
        MotionFixture f;
        f.Render();
        const Vector<PoolString> plain = f.Shaders();
        const size_t commands = f.device->commands.size();
        EXPECT_EQ(plain, (Vector<PoolString>{ShaderIds::lit3DInstanced, ShaderIds::tonemapAces}));
        EXPECT_EQ(f.renderer.colorTargetsMade, 1u);

        f.scene.post.taa.enabled = true;
        f.Render();
        EXPECT_NE(f.FindDraw(ShaderIds::cameraMotion), nullptr);
        // The motion target and the two histories
        EXPECT_EQ(f.renderer.colorTargetsMade, 4u);

        f.scene.post.taa.enabled = false;
        f.Render();
        EXPECT_EQ(f.Shaders(), plain);
        EXPECT_EQ(f.device->commands.size(), commands);
    }

    TEST(MotionPassTest, WithoutATonemapNothingOfTheMotionIsRecordedOrMade) {
        MotionFixture f;
        f.scene.post.tonemap = Tonemap::None;
        f.scene.post.view = PostView::Motion;
        f.scene.post.taa.enabled = true;

        f.Render();

        EXPECT_EQ(f.Shaders(), (Vector<PoolString>{ShaderIds::lit3DInstanced}));
        EXPECT_EQ(f.renderer.colorTargetsMade, 0u);
        EXPECT_EQ(f.device->pipelinesCreated, 1u);
    }

    TEST(MotionPassTest, ARefusedMotionPipelineGivesThePictureAndOneWarning) {
        MotionFixture f;
        f.device->refusePipeline = [](const PipelineDesc& desc) { return desc.shader == PoolString(ShaderIds::cameraMotion); };
        f.scene.post.view = PostView::Motion;
        LogRecorder log;

        f.Render();
        f.Render();

        EXPECT_EQ(f.Shaders(), (Vector<PoolString>{ShaderIds::lit3DInstanced, ShaderIds::tonemapAces}));
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Warning, {"motion vectors"}), 1u);
    }

}  // namespace BECore::Tests
