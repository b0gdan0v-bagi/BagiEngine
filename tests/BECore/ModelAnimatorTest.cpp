#include <BECore/Model/GltfImport.h>
#include <BECore/Model/ModelAnimator.h>
#include <Common/AllocCheck.h>
#include <Common/LogRecorder.h>
#include <Common/MathTestSupport.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TestFiles.h>
#include <cmath>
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

        bool IsFinite(const ModelTransform& local) {
            return std::isfinite(local.translation.x) && std::isfinite(local.translation.y) && std::isfinite(local.translation.z) && std::isfinite(local.scale.x) && std::isfinite(local.scale.y) &&
                   std::isfinite(local.scale.z) && std::isfinite(local.rotation.x) && std::isfinite(local.rotation.y) && std::isfinite(local.rotation.z) && std::isfinite(local.rotation.w);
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

        /// The names of the events that a step of @p seconds passes, in the order they are reported
        Vector<PoolString> Passed(ModelAnimator& animator, float seconds) {
            Vector<ModelPassedEvent> events;
            animator.Advance(seconds, &events);
            Vector<PoolString> names;
            for (const ModelPassedEvent& event : events) {
                names.push_back(event.name);
            }
            return names;
        }

        using Names = Vector<PoolString>;

        // The nodes of Walker()
        constexpr uint32_t kFrame = 0;
        constexpr uint32_t kPelvis = 1;
        constexpr uint32_t kKnee = 2;

        // The clips of Walker()
        constexpr uint32_t kStroll = 0;  // 1 s: 2 along Z of the pelvis's parent, with a bob
        constexpr uint32_t kRun = 1;     // 1 s: 6 along Z of the pelvis's parent

        ModelChannel PelvisKeys(std::initializer_list<float> times, std::initializer_list<Vec4> values) {
            ModelChannel channel;
            channel.node = kPelvis;
            channel.times.assign(times.begin(), times.end());
            channel.values.assign(values.begin(), values.end());
            return channel;
        }

        /// A pelvis 1 above its frame, skinned with the knee below it; the clips walk it along from where they begin, which is not the rest
        ModelData Walker() {
            ModelData model;
            model.nodes.resize(3);
            model.nodes[kPelvis].name = "pelvis"_intern;
            model.nodes[kPelvis].parent = kFrame;
            model.nodes[kPelvis].rest.translation = {0.0f, 1.0f, 0.0f};
            model.nodes[kKnee].parent = kPelvis;
            model.skins.emplace_back().joints = {kKnee, kPelvis};
            AddClip(model, "stroll"_intern, 1.0f, {PelvisKeys({0.0f, 0.5f, 1.0f}, {{0, 1, 5, 0}, {0, 1.5f, 6, 0}, {0, 1, 7, 0}})});
            AddClip(model, "run"_intern, 1.0f, {PelvisKeys({0.0f, 1.0f}, {{0, 1, 0, 0}, {0, 1, 6, 0}})});
            return model;
        }

        Vec3 PelvisIn(const ModelData& model, ModelAnimator& animator) {
            Vector<Mat4> world;
            ComputeWorldMatrices(model, PoseOf(animator), world);
            return At(world, kPelvis).TransformPoint({});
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

    // Whatever the fades, restarts and steps a caller hands over, calls return and the pose stays finite
    TEST(ModelAnimatorTest, AChainOfInterruptedFadesWithHostileNumbersEnds) {
        constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();
        constexpr float kInfinity = std::numeric_limits<float>::infinity();
        constexpr Array<float, 7> kFades = {0.0f, 1e-30f, 0.5f, 100.0f, kNaN, kInfinity, -1.0f};
        constexpr Array<float, 7> kSteps = {0.0f, 1e-30f, 0.016f, 1000.0f, 1e30f, kNaN, kInfinity};
        constexpr Array<uint32_t, 5> kClips = {kWalk, kLift, kWave, kReach, kStill};
        constexpr uint32_t kRounds = 1000;

        const ModelData body = Body();
        ModelAnimator animator(body);
        const uint32_t upper = animator.AddLayer();
        uint32_t interruptedByPlay = 0;
        uint32_t interruptedByStop = 0;
        for (uint32_t round = 0; round < kRounds; ++round) {
            const uint32_t layer = (round / 3) % 2 == 0 ? 0 : upper;
            // The fade and the step walk their lists at strides that drift apart, so every pair of a fade and a step meets;
            // equal strides modulo the list size would leave a fade running only in the rounds that start it
            const float fade = kFades[(round / kFades.size() + round) % kFades.size()];
            const bool startsFade = fade > 0.0f && std::isfinite(fade) && animator.IsFading(layer);
            if (round % 11 == 10) {
                interruptedByStop += startsFade && animator.GetClip(layer).has_value() ? 1 : 0;
                animator.Stop(layer, fade);
            } else {
                interruptedByPlay += startsFade ? 1 : 0;
                animator.Play(layer, {.clip = kClips[(round * 2) % kClips.size()], .loop = round % 3 != 0, .fade = fade, .restart = round % 4 < 2});
            }
            animator.Advance(kSteps[(round / kSteps.size() + round * 5) % kSteps.size()]);

            const ModelPose pose = PoseOf(animator);
            ASSERT_EQ(pose.locals.size(), body.nodes.size());
            for (size_t node = 0; node < pose.locals.size(); ++node) {
                ASSERT_TRUE(IsFinite(pose.locals[node])) << "round " << round << ", node " << node;
            }
        }
        // The chain has to cut running fades short, by Play and by Stop, or it pins nothing about a frozen pose
        EXPECT_GE(interruptedByPlay, 60u);
        EXPECT_GE(interruptedByStop, 5u);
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
        ASSERT_FALSE(sample.clips.empty()) << "the sample did not load: the clips below would be read out of range";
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
        const ModelClipEvent events[] = {{kWalk, 0.5f, "step"_intern}, {kLift, 0.2f, "lifted"_intern}};
        animator.SetEvents(events);
        animator.SetRootMotion(kLeg);
        ModelPose pose;
        animator.Evaluate(pose);
        Vector<ModelPassedEvent> passed;
        passed.reserve(4);
        ExpectNoAllocations([&] {
            animator.Advance(1.0f, &passed);
            animator.Evaluate(pose);
        });
        EXPECT_FALSE(passed.empty());
    }

    TEST(ModelAnimatorTest, EventsFireOnceAsTheClipPassesThem) {
        const ModelData body = Body();
        ModelAnimator animator(body);
        const ModelClipEvent events[] = {
            {kWalk, 1.0f, "end"_intern}, {kWalk, 0.5f, "middle"_intern}, {kWalk, 0.0f, "start"_intern}, {kWalk, 0.5f, "alsoMiddle"_intern}, {kLift, 0.5f, "lifted"_intern},
        };
        animator.SetEvents(events);

        animator.Play(0, {.clip = kWalk});
        EXPECT_EQ(Passed(animator, 0.0f), Names{});
        EXPECT_EQ(Passed(animator, 0.125f), (Names{"start"_intern}));
        EXPECT_EQ(Passed(animator, 0.375f), (Names{"middle"_intern, "alsoMiddle"_intern})) << "up to and including the new time";
        EXPECT_EQ(Passed(animator, 0.125f), Names{}) << "not from it again";
        EXPECT_EQ(Passed(animator, 0.375f), (Names{"end"_intern, "start"_intern})) << "both ends of a wrap";
        EXPECT_EQ(Passed(animator, 0.125f), Names{});
        EXPECT_EQ(Passed(animator, 3.0f), (Names{"middle"_intern, "alsoMiddle"_intern, "end"_intern, "start"_intern})) << "each once, however long the step";
        animator.SetTime(0, 0.75f);
        EXPECT_EQ(Passed(animator, 0.5f), (Names{"end"_intern, "start"_intern}));
        animator.SetTime(0, 0.0f);
        EXPECT_EQ(Passed(animator, 0.125f), Names{}) << "a seek is no play";

        animator.Play(0, {.clip = kWalk});
        EXPECT_EQ(Passed(animator, 0.125f), Names{}) << "the running clip is not started again";
        animator.Play(0, {.clip = kWalk, .loop = false, .restart = true});
        EXPECT_EQ(Passed(animator, 5.0f), (Names{"start"_intern, "middle"_intern, "alsoMiddle"_intern, "end"_intern}));
        EXPECT_EQ(Passed(animator, 1.0f), Names{}) << "a finished clip passes nothing";
    }

    TEST(ModelAnimatorTest, OnlyAClipThatIsShownReportsItsEvents) {
        const ModelData body = Body();
        ModelAnimator animator(body);
        const uint32_t upper = animator.AddLayer();
        const ModelClipEvent events[] = {{kWalk, 0.5f, "step"_intern}, {kLift, 0.5f, "lifted"_intern}};
        animator.SetEvents(events);

        animator.Play(0, {.clip = kWalk});
        animator.Play(0, {.clip = kLift, .fade = 1.0f});
        EXPECT_EQ(Passed(animator, 0.75f), (Names{"lifted"_intern})) << "not the clip that fades out";
        animator.Stop(0, 1.0f);
        animator.SetTime(0, 0.0f);
        EXPECT_EQ(Passed(animator, 0.75f), Names{}) << "not a stopped one";

        animator.Play(upper, {.clip = kWalk});
        animator.SetLayerWeight(upper, 0.0f);
        EXPECT_EQ(Passed(animator, 0.75f), Names{}) << "not a layer of weight 0";
        animator.SetLayerWeight(upper, 1.0f);
        Vector<ModelPassedEvent> passed;
        animator.Advance(1.0f, &passed);
        ASSERT_EQ(passed.size(), 1u);
        EXPECT_EQ(passed[0].layer, upper);
        EXPECT_EQ(passed[0].clip, kWalk);
        EXPECT_EQ(passed[0].name, "step"_intern);
    }

    TEST(ModelAnimatorTest, AnEventOutsideItsClipIsSaidAndNeverFires) {
        const ModelData body = Body();
        ModelAnimator animator(body);
        LogRecorder log;
        const ModelClipEvent events[] = {{kWalk, 1.5f, "late"_intern}, {kWalk, -0.5f, "early"_intern}, {kStill, 0.0f, "only"_intern}};
        animator.SetEvents(events);
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Warning, {"late", "walk"}), 1u);
        EXPECT_EQ(log.Count(LogLevel::Warning, {"early", "walk"}), 1u);

        animator.Play(0, {.clip = kWalk});
        EXPECT_EQ(Passed(animator, 3.0f), Names{});
        animator.Play(0, {.clip = kStill});
        EXPECT_EQ(Passed(animator, 1.0f), (Names{"only"_intern}));
        EXPECT_EQ(Passed(animator, 1.0f), Names{}) << "a clip of duration 0 does not go round";
    }

    TEST(ModelAnimatorTest, WithoutRootMotionTheRootGoesWhereTheClipSays) {
        const ModelData walker = Walker();
        ModelAnimator animator(walker);
        animator.Play(0, {.clip = kStroll});
        EXPECT_EQ(animator.Advance(0.5f), Vec3{});
        ExpectVecNear(PelvisIn(walker, animator), {0.0f, 1.5f, 6.0f});
    }

    TEST(ModelAnimatorTest, RootMotionAddsUpOverLoopsAndHoldsTheRoot) {
        const ModelData walker = Walker();
        EXPECT_EQ(FindRootJoint(walker), Optional<uint32_t>(kPelvis));
        ModelAnimator animator(walker);
        animator.SetRootMotion(kPelvis);
        animator.Play(0, {.clip = kStroll});
        Vec3 walked;
        for (int i = 0; i < 13; ++i) {
            walked = walked + animator.Advance(0.25f);
            EXPECT_NEAR(PelvisIn(walker, animator).z, 0.0f, kTolerance) << i;
        }
        ExpectVecNear(walked, {0.0f, 0.0f, 6.5f}, kTolerance);
        ExpectVecNear(PelvisIn(walker, animator), {0.0f, 1.25f, 0.0f}, kTolerance);

        animator.Play(0, {.clip = kStroll, .restart = true});
        ExpectVecNear(animator.Advance(3.25f), {0.0f, 0.0f, 6.5f}, kTolerance);
        animator.SetTime(0, 0.75f);
        animator.SetLayerWeight(0, 0.5f);
        ExpectVecNear(animator.Advance(0.5f), {0.0f, 0.0f, 0.5f}, kTolerance);
    }

    TEST(ModelAnimatorTest, RootMotionIsMeasuredInTheModelUnderATurnedAndScaledParent) {
        ModelData walker = Walker();
        // A quarter turn about X takes the parent's Y to the model's Z and its Z to the model's -Y
        walker.nodes[kFrame].rest.rotation = Quat::FromAxisAngle({1.0f, 0.0f, 0.0f}, kHalfTurn * 0.5f);
        walker.nodes[kFrame].rest.scale = {0.5f, 0.5f, 0.5f};
        walker.nodes[kFrame].rest.translation = {3.0f, 0.0f, 0.0f};
        walker.nodes[kPelvis].rest.translation = {0.0f, 0.0f, -2.0f};
        AddClip(walker, "crawl"_intern, 1.0f, {PelvisKeys({0.0f, 1.0f}, {{0, 0, -2, 0}, {0, 4, -3, 0}})});
        ModelAnimator animator(walker);
        animator.SetRootMotion(kPelvis);
        animator.Play(0, {.clip = Require(FindClip(walker, "crawl"_intern))});
        ExpectVecNear(animator.Advance(2.5f), {0.0f, 0.0f, 5.0f}, kTolerance);
        // Half way through: the height of the clip, over where the pelvis rests
        ExpectVecNear(PelvisIn(walker, animator), {3.0f, 1.25f, 0.0f}, kTolerance);
    }

    TEST(ModelAnimatorTest, RootMotionOfAFadeIsWeighedByItsShares) {
        const ModelData walker = Walker();
        ModelAnimator animator(walker);
        animator.SetRootMotion(kPelvis);
        animator.Play(0, {.clip = kStroll});
        animator.Play(0, {.clip = kRun, .fade = 1.0f});
        EXPECT_NEAR(animator.Advance(0.5f).z, 1.0f * 0.75f + 3.0f * 0.25f, kTolerance);
        EXPECT_NEAR(animator.Advance(0.5f).z, 1.0f * 0.25f + 3.0f * 0.75f, kTolerance);
        EXPECT_NEAR(animator.Advance(0.5f).z, 3.0f, kTolerance);

        animator.Stop(0, 0.5f);
        EXPECT_NEAR(animator.Advance(1.0f).z, 6.0f * 0.25f, kTolerance) << "the fade ends inside the step";
        EXPECT_NEAR(animator.Advance(1.0f).z, 0.0f, kTolerance);

        const uint32_t upper = animator.AddLayer();
        animator.Play(upper, {.clip = kRun});
        EXPECT_EQ(animator.Advance(0.5f), Vec3{}) << "only the base layer walks";
        ExpectVecNear(PelvisIn(walker, animator), {0.0f, 1.0f, 0.0f}, kTolerance);
    }

}  // namespace BECore::Tests
