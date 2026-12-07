#include <BECore/Model/GltfImport.h>
#include <BECore/Model/ModelAnimator.h>
#include <Common/AllocCheck.h>
#include <Common/MathTestSupport.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TestFiles.h>
#include <gtest/gtest.h>
#include <limits>
#include <numbers>

namespace BECore::Tests {

    namespace {

        constexpr float kTolerance = 1e-4f;
        constexpr float kHalfTurn = std::numbers::pi_v<float>;

        // The nodes of Body(): two branches under the hips
        constexpr uint32_t kHips = 0;
        constexpr uint32_t kLeg = 1;
        constexpr uint32_t kSpine = 2;
        constexpr uint32_t kArm = 3;

        // The clips of Body()
        constexpr uint32_t kWalk = 0;   // 1 s: the leg and the arm go from x 0 to 10
        constexpr uint32_t kLift = 1;   // 2 s: the leg stands at x 20
        constexpr uint32_t kWave = 2;   // 1 s: the arm stands at x 100, the leg at x -100
        constexpr uint32_t kReach = 3;  // 1 s: the arm stands at x 50
        constexpr uint32_t kStill = 4;  // no keys after 0: of duration 0, the leg at x 7

        ModelChannel Slide(uint32_t node, float fromX, float toX, float duration) {
            ModelChannel channel;
            channel.node = node;
            channel.path = ModelChannelPath::Translation;
            channel.times = {0.0f};
            channel.values = {{fromX, 0.0f, 0.0f, 0.0f}};
            if (duration > 0.0f) {
                channel.times.push_back(duration);
                channel.values.push_back({toX, 0.0f, 0.0f, 0.0f});
            }
            return channel;
        }

        void AddClip(ModelData& model, PoolString name, float duration, std::initializer_list<ModelChannel> channels) {
            ModelClip& clip = model.clips.emplace_back();
            clip.name = name;
            clip.duration = duration;
            clip.channels.assign(channels.begin(), channels.end());
        }

        ModelData Body() {
            ModelData model;
            model.nodes.resize(4);
            model.nodes[kHips].name = "hips"_intern;
            model.nodes[kLeg].name = "leg"_intern;
            model.nodes[kLeg].parent = kHips;
            model.nodes[kSpine].name = "spine"_intern;
            model.nodes[kSpine].parent = kHips;
            model.nodes[kArm].name = "arm"_intern;
            model.nodes[kArm].parent = kSpine;
            AddClip(model, "walk"_intern, 1.0f, {Slide(kLeg, 0.0f, 10.0f, 1.0f), Slide(kArm, 0.0f, 10.0f, 1.0f)});
            AddClip(model, "lift"_intern, 2.0f, {Slide(kLeg, 20.0f, 20.0f, 2.0f)});
            AddClip(model, "wave"_intern, 1.0f, {Slide(kArm, 100.0f, 100.0f, 1.0f), Slide(kLeg, -100.0f, -100.0f, 1.0f)});
            AddClip(model, "reach"_intern, 1.0f, {Slide(kArm, 50.0f, 50.0f, 1.0f)});
            AddClip(model, "still"_intern, 0.0f, {Slide(kLeg, 7.0f, 7.0f, 0.0f)});
            return model;
        }

        ModelData Sample() {
            const Vector<uint8_t> bytes = ReadFileBytes(Path(__FILE__).Parent() / "ModelData" / "sample_rig.glb");
            auto model = ImportGlb({bytes.data(), bytes.size()});
            return model ? std::move(*model) : ModelData{};
        }

        ModelPose PoseOf(ModelAnimator& animator) {
            ModelPose pose;
            animator.Evaluate(pose);
            return pose;
        }

        float XOf(ModelAnimator& animator, uint32_t node) {
            return PoseOf(animator).locals[node].translation.x;
        }

        void ExpectSamePose(const ModelPose& actual, const ModelPose& expected) {
            ASSERT_EQ(actual.locals.size(), expected.locals.size());
            for (size_t i = 0; i < actual.locals.size(); ++i) {
                SCOPED_TRACE(i);
                ExpectVecNear(actual.locals[i].translation, expected.locals[i].translation, kTolerance);
                ExpectVecNear(actual.locals[i].scale, expected.locals[i].scale, kTolerance);
                EXPECT_NEAR(std::abs(Dot(actual.locals[i].rotation, expected.locals[i].rotation)), 1.0f, kTolerance);
            }
        }

        float DegreesAboutZ(const Quat& rotation) {
            return rotation.ToEuler().z * 180.0f / kHalfTurn;
        }

    }  // namespace

    TEST(ModelAnimatorTest, ALoopWrapsAndAOneShotHoldsItsEnd) {
        const ModelData body = Body();
        ModelAnimator animator(body);
        EXPECT_EQ(FindClip(body, "lift"_intern), Optional<uint32_t>(kLift));
        EXPECT_FALSE(FindClip(body, "swim"_intern).has_value());

        animator.Play(0, {.clip = kWalk, .speed = 2.0f});
        animator.Advance(0.125f);
        EXPECT_NEAR(animator.GetTime(0), 0.25f, kTolerance);
        EXPECT_NEAR(XOf(animator, kLeg), 2.5f, kTolerance);
        animator.Advance(1.0f);
        EXPECT_NEAR(animator.GetTime(0), 0.25f, kTolerance);
        EXPECT_FALSE(animator.IsFinished(0));

        animator.Play(0, {.clip = kWalk, .loop = false, .restart = true});
        animator.Advance(0.75f);
        EXPECT_FALSE(animator.IsFinished(0));
        animator.Advance(5.0f);
        EXPECT_TRUE(animator.IsFinished(0));
        EXPECT_FLOAT_EQ(animator.GetTime(0), 1.0f);
        EXPECT_NEAR(XOf(animator, kLeg), 10.0f, kTolerance);

        animator.SetTime(0, -3.0f);
        EXPECT_FLOAT_EQ(animator.GetTime(0), 0.0f);
        animator.Play(0, {.clip = kWalk});
        animator.SetTime(0, -0.25f);
        EXPECT_NEAR(animator.GetTime(0), 0.75f, kTolerance);
        animator.SetTime(0, 2.5f);
        EXPECT_NEAR(animator.GetTime(0), 0.5f, kTolerance);
    }

    TEST(ModelAnimatorTest, StepsAndClipsThatGoNowhereAreHarmless) {
        const ModelData body = Body();
        ModelAnimator animator(body);
        animator.Play(0, {.clip = kWalk});
        animator.Advance(0.5f);
        for (const float step : {0.0f, -1.0f, std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity()}) {
            animator.Advance(step);
            EXPECT_FLOAT_EQ(animator.GetTime(0), 0.5f) << step;
        }
        animator.Play(0, {.clip = kWalk, .speed = -2.0f});
        animator.Advance(0.25f);
        EXPECT_FLOAT_EQ(animator.GetTime(0), 0.5f);

        for (const bool loop : {true, false}) {
            animator.Play(0, {.clip = kStill, .loop = loop, .restart = true});
            animator.Advance(3.0f);
            EXPECT_FLOAT_EQ(animator.GetTime(0), 0.0f);
            EXPECT_EQ(animator.IsFinished(0), !loop);
            EXPECT_FLOAT_EQ(XOf(animator, kLeg), 7.0f);
        }
    }

    TEST(ModelAnimatorTest, PlayingTheRunningClipAgainKeepsItsTime) {
        const ModelData body = Body();
        ModelAnimator animator(body);
        animator.Play(0, {.clip = kWalk});
        animator.Advance(0.5f);
        animator.Play(0, {.clip = kWalk, .loop = false, .speed = 2.0f, .fade = 1.0f});
        EXPECT_FLOAT_EQ(animator.GetTime(0), 0.5f);
        EXPECT_FALSE(animator.IsFading(0));
        animator.Advance(1.0f);
        EXPECT_TRUE(animator.IsFinished(0));
        animator.Play(0, {.clip = kWalk, .restart = true});
        EXPECT_FLOAT_EQ(animator.GetTime(0), 0.0f);
    }

    TEST(ModelAnimatorTest, ACrossFadeKeepsTheOutgoingClipPlaying) {
        const ModelData body = Body();
        ModelAnimator animator(body);
        animator.Play(0, {.clip = kWalk});
        animator.Advance(0.2f);
        animator.Play(0, {.clip = kLift, .fade = 0.4f});
        EXPECT_NEAR(XOf(animator, kLeg), 2.0f, kTolerance) << "nothing jumps when the fade starts";
        animator.Advance(0.2f);
        EXPECT_TRUE(animator.IsFading(0));
        // Half of walk at 0.4 s (4) and half of lift (20); the arm, which lift leaves alone, is half way back to rest
        EXPECT_NEAR(XOf(animator, kLeg), 12.0f, kTolerance);
        EXPECT_NEAR(XOf(animator, kArm), 2.0f, kTolerance);
        animator.Advance(0.2f);
        EXPECT_FALSE(animator.IsFading(0));
        EXPECT_NEAR(XOf(animator, kLeg), 20.0f, kTolerance);
        EXPECT_NEAR(XOf(animator, kArm), 0.0f, kTolerance);
    }

    TEST(ModelAnimatorTest, AFadeFromOrToNoClipGoesAgainstWhatIsBelow) {
        const ModelData body = Body();
        ModelAnimator animator(body);
        const uint32_t layer = animator.AddLayer();
        animator.Play(0, {.clip = kWalk});
        animator.Play(layer, {.clip = kWave, .fade = 1.0f});
        animator.Advance(0.25f);
        EXPECT_NEAR(XOf(animator, kArm), 2.5f + (100.0f - 2.5f) * 0.25f, kTolerance);
        animator.Advance(0.75f);
        animator.Stop(layer, 0.5f);
        EXPECT_FALSE(animator.GetClip(layer).has_value());
        animator.Advance(0.25f);
        EXPECT_NEAR(XOf(animator, kArm), 2.5f + (100.0f - 2.5f) * 0.5f, kTolerance);
        animator.Stop(layer, 0.5f);  // does not start the fade over
        animator.Advance(0.25f);
        EXPECT_FALSE(animator.IsFading(layer));
        EXPECT_NEAR(XOf(animator, kArm), 5.0f, kTolerance);

        animator.Play(layer, {.clip = kWave});
        animator.Stop(layer, 1.0f);
        animator.Stop(layer);
        EXPECT_FALSE(animator.IsFading(layer));
        EXPECT_NEAR(XOf(animator, kArm), 5.0f, kTolerance);
    }

    TEST(ModelAnimatorTest, AnInterruptedFadeGoesOnFromWhereItWas) {
        const ModelData body = Body();
        ModelAnimator animator(body);
        const uint32_t layer = animator.AddLayer();
        animator.Play(0, {.clip = kWalk});
        animator.Play(layer, {.clip = kWave});
        animator.Play(layer, {.clip = kReach, .fade = 1.0f});
        animator.Advance(0.5f);
        // The arm is half way from wave to reach; wave's leg is half way to the base layer's
        EXPECT_NEAR(XOf(animator, kArm), 75.0f, kTolerance);
        EXPECT_NEAR(XOf(animator, kLeg), -47.5f, kTolerance);

        const ModelPose before = PoseOf(animator);
        animator.Play(layer, {.clip = kLift, .fade = 1.0f});
        ExpectSamePose(PoseOf(animator), before);

        animator.Advance(0.25f);
        // The base layer goes on under what is left of the frozen layer: its leg is at 7.5 now
        EXPECT_NEAR(XOf(animator, kLeg), 7.5f * 0.75f * 0.5f + (-100.0f * 0.375f + 20.0f * 0.25f), kTolerance);
        EXPECT_NEAR(XOf(animator, kArm), 75.0f * 0.75f + 7.5f * 0.25f, kTolerance);

        const ModelPose again = PoseOf(animator);
        animator.Stop(layer, 0.5f);
        ExpectSamePose(PoseOf(animator), again);
        animator.Advance(0.5f);
        EXPECT_NEAR(XOf(animator, kLeg), 2.5f, kTolerance) << "walk at 1.25 s";
        EXPECT_NEAR(XOf(animator, kArm), 2.5f, kTolerance);
    }

    TEST(ModelAnimatorTest, ALayerMovesOnlyItsSubtreeAndWhatItsClipAnimates) {
        const ModelData body = Body();
        ModelAnimator animator(body);
        const uint32_t upper = animator.AddLayer();
        const PoolString joints[] = {"spine"_intern};
        animator.SetLayerMask(upper, joints);
        animator.Play(0, {.clip = kWalk});
        animator.Play(upper, {.clip = kWave});
        animator.Advance(0.5f);
        EXPECT_NEAR(XOf(animator, kArm), 100.0f, kTolerance);
        EXPECT_NEAR(XOf(animator, kLeg), 5.0f, kTolerance) << "outside the mask";

        animator.SetLayerWeight(upper, 0.25f);
        EXPECT_NEAR(XOf(animator, kArm), 5.0f + 95.0f * 0.25f, kTolerance);
        animator.SetLayerWeight(upper, 7.0f);
        EXPECT_NEAR(XOf(animator, kArm), 100.0f, kTolerance);
        animator.SetLayerWeight(upper, -1.0f);
        EXPECT_NEAR(XOf(animator, kArm), 5.0f, kTolerance);

        animator.SetLayerWeight(upper, 0.5f);
        animator.SetLayerMask(upper, {});
        EXPECT_NEAR(XOf(animator, kLeg), -47.5f, kTolerance);
        animator.Play(upper, {.clip = kReach, .fade = 1.0f});
        animator.Advance(1.0f);
        EXPECT_NEAR(XOf(animator, kLeg), 5.0f, kTolerance) << "walk at 1.5 s shows through";
    }

    TEST(ModelAnimatorTest, RotationsOfTheSampleBlendAlongTheArc) {
        const ModelData sample = Sample();
        const uint32_t tip = Require(FindNode(sample, "tip"_intern));
        const uint32_t root = Require(FindNode(sample, "root"_intern));
        ModelAnimator animator(sample);
        animator.Play(0, {.clip = Require(FindClip(sample, "bend"_intern)), .loop = false});
        animator.Advance(0.5f);
        EXPECT_NEAR(DegreesAboutZ(PoseOf(animator).locals[tip].rotation), 45.0f, 1e-2f);

        // sway at 0.5 s: the root has not hopped yet; its spline turns the tip by an angle of its own
        ModelPose sway;
        ResetToRest(sample, sway);
        SampleClip(sample.clips[Require(FindClip(sample, "sway"_intern))], 1.0f, sway);
        animator.Play(0, {.clip = Require(FindClip(sample, "sway"_intern)), .fade = 2.0f});
        animator.Advance(1.0f);
        const ModelPose pose = PoseOf(animator);
        EXPECT_NEAR(DegreesAboutZ(pose.locals[tip].rotation), (90.0f + DegreesAboutZ(sway.locals[tip].rotation)) * 0.5f, 1e-2f);
        EXPECT_NEAR(pose.locals[root].translation.y, 0.125f, kTolerance) << "half of the hop";
    }

    TEST(ModelAnimatorTest, ASteadyStepAllocatesNothing) {
        const ModelData body = Body();
        ModelAnimator animator(body);
        const uint32_t upper = animator.AddLayer();
        const PoolString joints[] = {"spine"_intern};
        animator.SetLayerMask(upper, joints);
        animator.Play(0, {.clip = kWalk});
        animator.Play(0, {.clip = kLift, .fade = 100.0f});
        animator.Play(upper, {.clip = kWave});
        animator.Play(upper, {.clip = kReach, .fade = 100.0f});
        animator.Advance(0.1f);
        animator.Play(upper, {.clip = kWalk, .fade = 100.0f});  // from a frozen pose
        ModelPose pose;
        animator.Evaluate(pose);
        ExpectNoAllocations([&] {
            animator.Advance(0.1f);
            animator.Evaluate(pose);
        });
    }

}  // namespace BECore::Tests
