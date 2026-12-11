#include <BECore/Skeleton2D/SkeletonAnimator.h>
#include <BECore/SkeletonTest/SkeletonTestData.h>
#include <Common/AllocCheck.h>
#include <cmath>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr float kTolerance = 1e-3f;

        /// The steps of these tests are powers of two, so the times add up exactly
        constexpr float kQuarter = 0.25f;
        constexpr float kHalf = 0.5f;

        /// Clips of the two-clip skeleton
        constexpr uint32_t kClipA = 0;
        constexpr uint32_t kClipB = 1;
        constexpr uint32_t kClipC = 2;
        constexpr uint32_t kClipFlat = 3;

        SkeletonClip MakeConstantClip(const char* name, float rotation, float x) {
            SkeletonClip clip;
            clip.name = PoolString::Intern(name);
            clip.duration = 1.0f;
            SkeletonBoneTimeline timeline;
            timeline.bone = 0;
            timeline.rotate = {MakeKey(0.0f, rotation)};
            timeline.translate = {MakeKey(0.0f, x, 0.0f)};
            clip.boneTimelines = {timeline};
            return clip;
        }

        /**
         * @brief One bone and four clips of one second that hold a value: `a` turns it 40 degrees and moves it 10, `b` 80 and 30, `c` 100 and 50.
         *
         * The fourth, `flat`, has no timeline and no event: a track that plays it covers nothing.
         */
        SkeletonData MakeTwoClipSkeleton() {
            SkeletonData data;
            data.bones.resize(1);
            data.bones[0].name = "bone"_intern;
            data.slots.resize(1);
            data.slots[0].name = "slot"_intern;
            data.skins.resize(1);
            data.clips = {MakeConstantClip("a", 40.0f, 10.0f), MakeConstantClip("b", 80.0f, 30.0f), MakeConstantClip("c", 100.0f, 50.0f)};
            data.clips.push_back(SkeletonClip{});
            data.clips[kClipFlat].name = "flat"_intern;
            data.clips[kClipFlat].duration = 1.0f;
            return data;
        }

        SkeletonClipEvent MakeEventAt(float time) {
            SkeletonClipEvent event;
            event.name = "event"_intern;
            event.time = time;
            return event;
        }

        SkeletonPlayback MakePlayback(uint32_t clip, float fade = 0.0f, bool loop = true) {
            SkeletonPlayback playback;
            playback.clip = clip;
            playback.fade = fade;
            playback.loop = loop;
            return playback;
        }

        float RotationOf(const SkeletonPose& pose, uint32_t bone = 0) {
            return pose.Locals()[bone].rotation;
        }

        /// A skeleton with a pose and an animator over it
        struct Rig {
            explicit Rig(SkeletonData skeleton) : data(eastl::move(skeleton)), pose(data), animator(pose) {}

            SkeletonData data;
            SkeletonPose pose;
            SkeletonAnimator animator;
        };

        Vector<PoolString> Names(std::initializer_list<const char*> names) {
            Vector<PoolString> result;
            for (const char* name : names) {
                result.push_back(PoolString::Intern(name));
            }
            return result;
        }

        Span<const PoolString> AsSpan(const Vector<PoolString>& names) {
            return {names.data(), names.size()};
        }

    }  // namespace

    TEST(SkeletonAnimatorTest, OneTrackGivesKnownBoneTransformsAtFixedTimes) {
        Rig rig(MakeArmSkeleton());
        rig.animator.Play(0, MakePlayback(ArmSkeleton::kWaveClip));
        rig.animator.Advance(kQuarter);
        rig.animator.Evaluate();
        EXPECT_EQ(rig.animator.GetTime(0), kQuarter);
        // The wave at 0.25: the elbow's rotation is half way of its bezier (16), its scale (1.25, 0.875)
        const Affine2D& elbow = rig.pose.World()[ArmSkeleton::kElbow];
        EXPECT_NEAR(RotationOf(rig.pose, ArmSkeleton::kElbow), 16.0f, kTolerance);
        EXPECT_NEAR(elbow.axisX.x, 1.25f * 0.9612617f, kTolerance);
        EXPECT_NEAR(elbow.axisX.y, 1.25f * 0.2756374f, kTolerance);
        EXPECT_EQ(elbow.origin, (Vec2{10.0f, 0.0f}));
        // The hand's translation is stepped at 0: it sits 10 along the elbow's x axis, which is 12.5 long in the world
        EXPECT_NEAR(rig.pose.World()[ArmSkeleton::kHand].origin.x, 10.0f + 10.0f * 1.25f * 0.9612617f, kTolerance);
        EXPECT_NEAR(rig.pose.World()[ArmSkeleton::kHand].origin.y, 10.0f * 1.25f * 0.2756374f, kTolerance);

        rig.animator.Advance(kQuarter);
        rig.animator.Evaluate();
        EXPECT_EQ(RotationOf(rig.pose, ArmSkeleton::kElbow), 32.0f);
    }

    TEST(SkeletonAnimatorTest, ALoopingClipWrapsAndAOneShotHoldsItsEnd) {
        Rig rig(MakeArmSkeleton());
        rig.animator.Play(0, MakePlayback(ArmSkeleton::kWaveClip));
        for (int i = 0; i < 5; ++i) {
            rig.animator.Advance(kQuarter);
        }
        EXPECT_EQ(rig.animator.GetTime(0), kQuarter);
        EXPECT_FALSE(rig.animator.IsFinished(0));

        rig.animator.Play(0, MakePlayback(ArmSkeleton::kWaveClip, 0.0f, false));
        rig.animator.Advance(kHalf);
        EXPECT_FALSE(rig.animator.IsFinished(0));
        rig.animator.Advance(kHalf);
        EXPECT_TRUE(rig.animator.IsFinished(0));
        rig.animator.Advance(kHalf);
        rig.animator.Evaluate();
        EXPECT_EQ(rig.animator.GetTime(0), 1.0f);
        EXPECT_TRUE(rig.animator.IsFinished(0));
        EXPECT_EQ(rig.pose.Locals()[ArmSkeleton::kElbow].scaleX, 2.0f);
    }

    TEST(SkeletonAnimatorTest, ATrackWithNoClipLeavesTheSetupPose) {
        Rig rig(MakeArmSkeleton());
        rig.animator.Evaluate();
        EXPECT_FALSE(rig.animator.GetClip(0).has_value());
        EXPECT_EQ(rig.pose.World()[ArmSkeleton::kHand].origin, (Vec2{20.0f, 0.0f}));
    }

    TEST(SkeletonAnimatorTest, ACrossFadeMixesLinearlyInTime) {
        Rig rig(MakeTwoClipSkeleton());
        rig.animator.Play(0, MakePlayback(kClipA));
        rig.animator.Evaluate();
        EXPECT_EQ(RotationOf(rig.pose), 40.0f);

        rig.animator.Play(0, MakePlayback(kClipB, 1.0f));
        rig.animator.Evaluate();
        EXPECT_EQ(RotationOf(rig.pose), 40.0f);

        rig.animator.Advance(kQuarter);
        rig.animator.Evaluate();
        EXPECT_FLOAT_EQ(RotationOf(rig.pose), 50.0f);
        EXPECT_FLOAT_EQ(rig.pose.Locals()[0].x, 15.0f);

        rig.animator.Advance(kQuarter);
        rig.animator.Evaluate();
        EXPECT_FLOAT_EQ(RotationOf(rig.pose), 60.0f);
        EXPECT_FLOAT_EQ(rig.pose.Locals()[0].x, 20.0f);

        rig.animator.Advance(kHalf);
        rig.animator.Evaluate();
        EXPECT_EQ(RotationOf(rig.pose), 80.0f);
        EXPECT_EQ(rig.pose.Locals()[0].x, 30.0f);
    }

    TEST(SkeletonAnimatorTest, ACrossFadeBetweenAnglesTakesTheShorterTurn) {
        SkeletonData data = MakeTwoClipSkeleton();
        data.clips[kClipA].boneTimelines[0].rotate[0].v0 = 350.0f;
        data.clips[kClipB].boneTimelines[0].rotate[0].v0 = 10.0f;
        Rig rig(eastl::move(data));
        rig.animator.Play(0, MakePlayback(kClipA));
        rig.animator.Play(0, MakePlayback(kClipB, 1.0f));
        rig.animator.Advance(kHalf);
        rig.animator.Evaluate();
        EXPECT_NEAR(std::remainder(RotationOf(rig.pose), 360.0f), 0.0f, kTolerance);
    }

    TEST(SkeletonAnimatorTest, TheOutgoingClipGoesOnPlayingDuringTheFade) {
        Rig rig(MakeArmSkeleton());
        rig.animator.Play(0, MakePlayback(ArmSkeleton::kWaveClip));
        rig.animator.Play(0, MakePlayback(ArmSkeleton::kIdleClip, 1.0f));
        rig.animator.Advance(kHalf);
        rig.animator.Evaluate();
        // At 0.5 of the fade the idle is at 0.5 (a rotation of 4) and the wave at 0.5 (32): the mix is 18
        EXPECT_NEAR(RotationOf(rig.pose, ArmSkeleton::kElbow), 18.0f, kTolerance);
    }

    TEST(SkeletonAnimatorTest, AnInterruptedFadeStartsFromTheTrackAsItWas) {
        Rig rig(MakeTwoClipSkeleton());
        rig.animator.Play(0, MakePlayback(kClipA));
        rig.animator.Play(0, MakePlayback(kClipB, 1.0f));
        rig.animator.Advance(kHalf);
        rig.animator.Evaluate();
        ASSERT_FLOAT_EQ(RotationOf(rig.pose), 60.0f);

        rig.animator.Play(0, MakePlayback(kClipC, 1.0f));
        rig.animator.Evaluate();
        EXPECT_FLOAT_EQ(RotationOf(rig.pose), 60.0f);
        EXPECT_FLOAT_EQ(rig.pose.Locals()[0].x, 20.0f);

        rig.animator.Advance(kHalf);
        rig.animator.Evaluate();
        EXPECT_FLOAT_EQ(RotationOf(rig.pose), 80.0f);

        rig.animator.Advance(kHalf);
        rig.animator.Evaluate();
        EXPECT_EQ(RotationOf(rig.pose), 100.0f);
    }

    TEST(SkeletonAnimatorTest, AFadeThatInterruptsAFadeToNothingKeepsWhatWasShown) {
        Rig rig(MakeTwoClipSkeleton());
        rig.animator.Play(0, MakePlayback(kClipA));
        rig.animator.Stop(0, 1.0f);
        rig.animator.Advance(kHalf);
        rig.animator.Evaluate();
        // The clip covers half of the way back to the setup rotation 0
        ASSERT_FLOAT_EQ(RotationOf(rig.pose), 20.0f);
        rig.animator.Play(0, MakePlayback(kClipB, 1.0f));
        rig.animator.Evaluate();
        EXPECT_FLOAT_EQ(RotationOf(rig.pose), 20.0f);
        rig.animator.Advance(kHalf);
        rig.animator.Evaluate();
        EXPECT_FLOAT_EQ(RotationOf(rig.pose), 50.0f);
    }

    TEST(SkeletonAnimatorTest, PlayingTheSameClipAgainKeepsItsTimeUnlessItRestarts) {
        Rig rig(MakeArmSkeleton());
        rig.animator.Play(0, MakePlayback(ArmSkeleton::kWaveClip, 1.0f));
        rig.animator.Advance(kHalf);
        // Every frame, as game code may: no new fade, no restart
        rig.animator.Play(0, MakePlayback(ArmSkeleton::kWaveClip, 1.0f));
        EXPECT_EQ(rig.animator.GetTime(0), kHalf);
        SkeletonPlayback again = MakePlayback(ArmSkeleton::kWaveClip);
        again.restart = true;
        rig.animator.Play(0, again);
        EXPECT_EQ(rig.animator.GetTime(0), 0.0f);
    }

    TEST(SkeletonAnimatorTest, PlayTakesTheLoopAndTheSpeedOfTheSameClip) {
        Rig rig(MakeArmSkeleton());
        rig.animator.Play(0, MakePlayback(ArmSkeleton::kWaveClip));
        SkeletonPlayback slow = MakePlayback(ArmSkeleton::kWaveClip, 0.0f, false);
        slow.speed = 0.5f;
        rig.animator.Play(0, slow);
        rig.animator.Advance(kHalf);
        EXPECT_EQ(rig.animator.GetTime(0), kQuarter);
        rig.animator.Advance(4.0f);
        EXPECT_TRUE(rig.animator.IsFinished(0));
    }

    TEST(SkeletonAnimatorTest, StopWhileItFadesOutLeavesTheFadeRunning) {
        Rig rig(MakeTwoClipSkeleton());
        rig.animator.Play(0, MakePlayback(kClipA));
        rig.animator.Stop(0, 1.0f);
        EXPECT_FALSE(rig.animator.GetClip(0).has_value());
        rig.animator.Advance(kHalf);
        rig.animator.Stop(0, 1.0f);
        rig.animator.Advance(kHalf);
        rig.animator.Evaluate();
        EXPECT_EQ(RotationOf(rig.pose), 0.0f);
    }

    TEST(SkeletonAnimatorTest, AStopWithNoFadeCuts) {
        Rig rig(MakeTwoClipSkeleton());
        rig.animator.Play(0, MakePlayback(kClipA));
        rig.animator.Stop(0);
        rig.animator.Evaluate();
        EXPECT_EQ(RotationOf(rig.pose), 0.0f);
    }

    TEST(SkeletonAnimatorTest, ASpeedBelowZeroOrNotANumberIsZeroAndAStepThatIsNotAboveZeroDoesNothing) {
        Rig rig(MakeArmSkeleton());
        SkeletonPlayback playback = MakePlayback(ArmSkeleton::kWaveClip);
        playback.speed = -1.0f;
        rig.animator.Play(0, playback);
        rig.animator.Advance(kHalf);
        EXPECT_EQ(rig.animator.GetTime(0), 0.0f);
        playback.speed = std::numeric_limits<float>::quiet_NaN();
        rig.animator.Play(0, playback);
        rig.animator.Advance(kHalf);
        EXPECT_EQ(rig.animator.GetTime(0), 0.0f);
        playback.speed = 1.0f;
        rig.animator.Play(0, playback);
        for (const float step : {0.0f, -1.0f, std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity()}) {
            rig.animator.Advance(step);
            EXPECT_EQ(rig.animator.GetTime(0), 0.0f);
        }
    }

    TEST(SkeletonAnimatorTest, ASecondTrackCoversTheFirstByItsWeightOnlyWhereItsClipHasATimeline) {
        Rig rig(MakeTwoClipSkeleton());
        const uint32_t second = rig.animator.AddTrack();
        rig.animator.Play(0, MakePlayback(kClipA));
        rig.animator.Play(second, MakePlayback(kClipB));
        rig.animator.Evaluate();
        EXPECT_EQ(RotationOf(rig.pose), 80.0f);
        rig.animator.SetTrackWeight(second, 0.5f);
        rig.animator.Evaluate();
        EXPECT_EQ(RotationOf(rig.pose), 60.0f);
        rig.animator.SetTrackWeight(second, 0.0f);
        rig.animator.Evaluate();
        EXPECT_EQ(RotationOf(rig.pose), 40.0f);
        // A clip with no timeline covers nothing, whatever its weight
        rig.animator.SetTrackWeight(second, 1.0f);
        rig.animator.Play(second, MakePlayback(kClipFlat));
        rig.animator.Evaluate();
        EXPECT_EQ(RotationOf(rig.pose), 40.0f);
    }

    TEST(SkeletonAnimatorTest, AWeightIsKeptToZeroToOne) {
        Rig rig(MakeTwoClipSkeleton());
        const uint32_t second = rig.animator.AddTrack();
        rig.animator.Play(0, MakePlayback(kClipA));
        rig.animator.Play(second, MakePlayback(kClipB));
        rig.animator.SetTrackWeight(second, 5.0f);
        rig.animator.Evaluate();
        EXPECT_EQ(RotationOf(rig.pose), 80.0f);
        rig.animator.SetTrackWeight(second, -1.0f);
        rig.animator.Evaluate();
        EXPECT_EQ(RotationOf(rig.pose), 40.0f);
    }

    TEST(SkeletonAnimatorTest, AMaskedTrackLeavesTheOtherBonesToTheTrackBelow) {
        Rig rig(MakeArmSkeleton());
        const uint32_t second = rig.animator.AddTrack();
        const Vector<PoolString> hand = Names({"hand"});
        rig.animator.SetTrackMask(second, AsSpan(hand));
        // The idle breathes the elbow, the wave moves the elbow and the hand: with the mask only its hand shows
        rig.animator.Play(0, MakePlayback(ArmSkeleton::kIdleClip));
        rig.animator.Play(second, MakePlayback(ArmSkeleton::kWaveClip, 0.0f, false));
        rig.animator.Advance(1.0f);
        rig.animator.Evaluate();
        EXPECT_EQ(RotationOf(rig.pose, ArmSkeleton::kElbow), 8.0f);
        EXPECT_EQ(rig.pose.Locals()[ArmSkeleton::kElbow].scaleX, 1.0f);
        EXPECT_EQ(rig.pose.Locals()[ArmSkeleton::kHand].shearX, 8.0f);
        EXPECT_EQ(rig.pose.SlotColors()[ArmSkeleton::kArmSlot].r, 255);
        EXPECT_EQ(rig.pose.DrawOrder()[0], 0u);

        rig.animator.SetTrackMask(second, {});
        rig.animator.Evaluate();
        EXPECT_EQ(RotationOf(rig.pose, ArmSkeleton::kElbow), 0.0f);
        EXPECT_EQ(rig.pose.Locals()[ArmSkeleton::kElbow].scaleX, 2.0f);
    }

    TEST(SkeletonAnimatorTest, AMaskTakesTheBonesBelowTheOnesNamed) {
        Rig rig(MakeArmSkeleton());
        const uint32_t second = rig.animator.AddTrack();
        const Vector<PoolString> elbow = Names({"elbow", "no such bone"});
        rig.animator.SetTrackMask(second, AsSpan(elbow));
        rig.animator.Play(second, MakePlayback(ArmSkeleton::kWaveClip, 0.0f, false));
        rig.animator.Advance(1.0f);
        rig.animator.Evaluate();
        // The elbow named and the hand under it
        EXPECT_EQ(rig.pose.Locals()[ArmSkeleton::kElbow].scaleX, 2.0f);
        EXPECT_EQ(rig.pose.Locals()[ArmSkeleton::kHand].shearX, 8.0f);
    }

    TEST(SkeletonAnimatorTest, AMaskedTrackFadesInsideItsMaskToo) {
        Rig rig(MakeArmSkeleton());
        const uint32_t second = rig.animator.AddTrack();
        const Vector<PoolString> hand = Names({"hand"});
        rig.animator.SetTrackMask(second, AsSpan(hand));
        rig.animator.Play(second, MakePlayback(ArmSkeleton::kWaveClip, 1.0f, false));
        rig.animator.Advance(kHalf);
        rig.animator.Evaluate();
        // The wave's shear is 4 at 0.5 and the fade brings it in by half; the elbow is outside the mask
        EXPECT_EQ(rig.pose.Locals()[ArmSkeleton::kElbow].scaleX, 1.0f);
        EXPECT_NEAR(rig.pose.Locals()[ArmSkeleton::kHand].shearX, 2.0f, kTolerance);
    }

    TEST(SkeletonAnimatorTest, ATrackThatFadesOutShowsWhatIsBelowMoreAndMore) {
        Rig rig(MakeTwoClipSkeleton());
        const uint32_t second = rig.animator.AddTrack();
        rig.animator.Play(0, MakePlayback(kClipA));
        rig.animator.Play(second, MakePlayback(kClipB));
        rig.animator.Stop(second, 1.0f);
        rig.animator.Advance(kQuarter);
        rig.animator.Evaluate();
        // 3/4 of 80 over the 40 below, by the share of the clip that is left
        EXPECT_FLOAT_EQ(RotationOf(rig.pose), 40.0f + (80.0f - 40.0f) * 0.75f);
        rig.animator.Advance(1.0f);
        rig.animator.Evaluate();
        EXPECT_EQ(RotationOf(rig.pose), 40.0f);
    }

    TEST(SkeletonAnimatorTest, IsMovingFollowsWhatCanStillChangeThePose) {
        Rig rig(MakeTwoClipSkeleton());
        EXPECT_FALSE(rig.animator.IsMoving()) << "nothing was played";

        rig.animator.Play(0, MakePlayback(kClipA));
        EXPECT_TRUE(rig.animator.IsMoving());
        rig.animator.Advance(3.0f);
        EXPECT_TRUE(rig.animator.IsMoving()) << "a loop never ends";

        rig.animator.Play(0, MakePlayback(kClipB, 0.0f, false));
        rig.animator.Advance(kHalf);
        EXPECT_TRUE(rig.animator.IsMoving());
        rig.animator.Advance(kHalf);
        EXPECT_TRUE(rig.animator.IsFinished(0));
        EXPECT_FALSE(rig.animator.IsMoving()) << "a one-shot at its end";
    }

    TEST(SkeletonAnimatorTest, IsMovingWhileAFadeRunsAndNotAfterIt) {
        Rig rig(MakeTwoClipSkeleton());
        rig.animator.Play(0, MakePlayback(kClipA, 0.0f, false));
        rig.animator.Advance(2.0f);
        ASSERT_FALSE(rig.animator.IsMoving());

        rig.animator.Stop(0, 1.0f);
        EXPECT_TRUE(rig.animator.IsMoving()) << "a fade out to nothing";
        rig.animator.Advance(kHalf);
        EXPECT_TRUE(rig.animator.IsMoving());
        rig.animator.Advance(kHalf);
        EXPECT_FALSE(rig.animator.IsMoving());

        rig.animator.Play(0, MakePlayback(kClipA, kHalf, false));
        rig.animator.Advance(kQuarter);
        // Over a fade that runs: the interrupting fade comes from a kept content and ends like any other
        rig.animator.Play(0, MakePlayback(kClipB, kHalf, false));
        rig.animator.Advance(3.0f);
        EXPECT_FALSE(rig.animator.IsMoving());
    }

    TEST(SkeletonAnimatorTest, ATrackOfNoWeightOrNoSpeedIsNotMoving) {
        Rig rig(MakeTwoClipSkeleton());
        const uint32_t second = rig.animator.AddTrack();
        rig.animator.Play(second, MakePlayback(kClipB));
        ASSERT_TRUE(rig.animator.IsMoving());
        rig.animator.SetTrackWeight(second, 0.0f);
        EXPECT_FALSE(rig.animator.IsMoving());

        rig.animator.SetTrackWeight(second, 1.0f);
        SkeletonPlayback frozen = MakePlayback(kClipB);
        frozen.speed = 0.0f;
        rig.animator.Play(second, frozen);
        EXPECT_FALSE(rig.animator.IsMoving());
    }

    TEST(SkeletonAnimatorTest, AnEventFiresOncePerLoop) {
        Rig rig(MakeArmSkeleton());
        rig.animator.Play(0, MakePlayback(ArmSkeleton::kWaveClip));
        uint32_t steps = 0;
        uint32_t lands = 0;
        for (int i = 0; i < 12; ++i) {
            for (const SkeletonPassedEvent& event : rig.animator.Advance(kQuarter)) {
                EXPECT_EQ(event.track, 0u);
                EXPECT_EQ(event.clip, ArmSkeleton::kWaveClip);
                if (event.name == "step"_intern) {
                    EXPECT_EQ(event.eventIndex, 0u);
                    ++steps;
                } else if (event.name == "land"_intern) {
                    EXPECT_EQ(event.eventIndex, 1u);
                    ++lands;
                }
            }
        }
        EXPECT_EQ(steps, 3u);
        EXPECT_EQ(lands, 3u);
    }

    TEST(SkeletonAnimatorTest, TheEventAtTheEndOfTheClipComesAtTheEndOfTheLoopAndNotAgainAtItsStart) {
        Rig rig(MakeArmSkeleton());
        rig.animator.Play(0, MakePlayback(ArmSkeleton::kWaveClip));
        rig.animator.Advance(kHalf);
        // 0.5 to 1.0, which is the start of the next loop
        Span<const SkeletonPassedEvent> passed = rig.animator.Advance(kHalf);
        ASSERT_EQ(passed.size(), 1u);
        EXPECT_EQ(passed[0].name, "land"_intern);
        EXPECT_EQ(rig.animator.GetTime(0), 0.0f);
        EXPECT_TRUE(rig.animator.Advance(kQuarter - 0.125f).empty());
    }

    TEST(SkeletonAnimatorTest, AnEventAtTheStartOfTheClipComesWithTheFirstStepOfAPlayAndOnEveryWrap) {
        SkeletonData data = MakeTwoClipSkeleton();
        data.clips[kClipA].events = {MakeEventAt(0.0f)};
        Rig rig(eastl::move(data));
        rig.animator.Play(0, MakePlayback(kClipA));
        EXPECT_EQ(rig.animator.Advance(kHalf).size(), 1u);
        EXPECT_TRUE(rig.animator.Advance(kQuarter).empty());
        // The wrap to the start of the next loop
        EXPECT_EQ(rig.animator.Advance(kHalf).size(), 1u);
        EXPECT_TRUE(rig.animator.Advance(kQuarter).empty());
    }

    TEST(SkeletonAnimatorTest, AClipOfNoDurationReportsItsEventsOnce) {
        SkeletonData data = MakeTwoClipSkeleton();
        data.clips[kClipA].duration = 0.0f;
        data.clips[kClipA].events = {MakeEventAt(0.0f)};
        Rig rig(eastl::move(data));
        rig.animator.Play(0, MakePlayback(kClipA));
        EXPECT_EQ(rig.animator.Advance(kQuarter).size(), 1u);
        EXPECT_TRUE(rig.animator.Advance(kQuarter).empty());
        rig.animator.Evaluate();
        EXPECT_EQ(RotationOf(rig.pose), 40.0f);
    }

    TEST(SkeletonAnimatorTest, AOneShotReportsTheEventAtItsEndOnce) {
        Rig rig(MakeArmSkeleton());
        rig.animator.Play(0, MakePlayback(ArmSkeleton::kWaveClip, 0.0f, false));
        EXPECT_EQ(rig.animator.Advance(kHalf).size(), 1u);
        EXPECT_EQ(rig.animator.Advance(kHalf).size(), 1u);
        EXPECT_TRUE(rig.animator.Advance(kHalf).empty());
    }

    TEST(SkeletonAnimatorTest, AStepAsLongAsTheClipPassesEveryEventOnceInTheOrderPassed) {
        Rig rig(MakeArmSkeleton());
        rig.animator.Play(0, MakePlayback(ArmSkeleton::kWaveClip));
        rig.animator.Advance(kHalf);
        // From 0.5 round to 0.5: land (1.0) and then step (0.25), nothing twice
        Span<const SkeletonPassedEvent> passed = rig.animator.Advance(1.0f);
        ASSERT_EQ(passed.size(), 2u);
        EXPECT_EQ(passed[0].name, "land"_intern);
        EXPECT_EQ(passed[1].name, "step"_intern);
        // Several clips long
        EXPECT_EQ(rig.animator.Advance(2.5f).size(), 2u);
    }

    TEST(SkeletonAnimatorTest, AFirstStepAsLongAsTheClipPassesEveryEventOnce) {
        Rig rig(MakeArmSkeleton());
        rig.animator.Play(0, MakePlayback(ArmSkeleton::kWaveClip));
        Span<const SkeletonPassedEvent> passed = rig.animator.Advance(1.0f);
        ASSERT_EQ(passed.size(), 2u);
        EXPECT_EQ(passed[0].name, "step"_intern);
        EXPECT_EQ(passed[1].name, "land"_intern);
    }

    TEST(SkeletonAnimatorTest, EventsOutOfOrderInTheFileComeInTimeOrder) {
        SkeletonData data = MakeTwoClipSkeleton();
        data.clips[kClipA].events = {MakeEventAt(0.75f), MakeEventAt(0.25f)};
        data.clips[kClipA].events[0].name = "late"_intern;
        data.clips[kClipA].events[1].name = "early"_intern;
        Rig rig(eastl::move(data));
        rig.animator.Play(0, MakePlayback(kClipA));
        Span<const SkeletonPassedEvent> passed = rig.animator.Advance(kHalf + kQuarter + 0.125f);
        ASSERT_EQ(passed.size(), 2u);
        EXPECT_EQ(passed[0].name, "early"_intern);
        EXPECT_EQ(passed[1].name, "late"_intern);
    }

    TEST(SkeletonAnimatorTest, ASeekReportsNoEvents) {
        Rig rig(MakeArmSkeleton());
        rig.animator.Play(0, MakePlayback(ArmSkeleton::kWaveClip));
        rig.animator.SetTime(0, 0.5f);
        EXPECT_EQ(rig.animator.GetTime(0), 0.5f);
        // Past the step event at 0.25 and on to 0.5625: the seek jumped over it
        EXPECT_TRUE(rig.animator.Advance(0.0625f).empty());
        // A seek of a looping clip wraps, a one-shot is kept inside
        rig.animator.SetTime(0, 2.25f);
        EXPECT_EQ(rig.animator.GetTime(0), 0.25f);
        rig.animator.Play(0, MakePlayback(ArmSkeleton::kWaveClip, 0.0f, false));
        rig.animator.SetTime(0, 5.0f);
        EXPECT_EQ(rig.animator.GetTime(0), 1.0f);
        EXPECT_TRUE(rig.animator.IsFinished(0));
    }

    TEST(SkeletonAnimatorTest, AStoppedTrackAFadingOutClipAndATrackOfNoWeightReportNothing) {
        Rig rig(MakeArmSkeleton());
        const uint32_t second = rig.animator.AddTrack();
        rig.animator.Play(second, MakePlayback(ArmSkeleton::kWaveClip));
        rig.animator.SetTrackWeight(second, 0.0f);
        EXPECT_TRUE(rig.animator.Advance(1.0f).empty());
        rig.animator.SetTrackWeight(second, 1.0f);
        rig.animator.Stop(second, 1.0f);
        EXPECT_TRUE(rig.animator.Advance(1.0f).empty());

        // The wave fades out under the idle, which has no events
        rig.animator.Play(0, MakePlayback(ArmSkeleton::kWaveClip));
        rig.animator.Play(0, MakePlayback(ArmSkeleton::kIdleClip, 4.0f));
        EXPECT_TRUE(rig.animator.Advance(1.0f).empty());
        EXPECT_TRUE(rig.animator.Advance(1.0f).empty());
    }

    TEST(SkeletonAnimatorTest, EachTrackReportsItsOwnEventsWithItsIndex) {
        Rig rig(MakeArmSkeleton());
        const uint32_t second = rig.animator.AddTrack();
        rig.animator.Play(0, MakePlayback(ArmSkeleton::kWaveClip));
        rig.animator.Play(second, MakePlayback(ArmSkeleton::kWaveClip));
        Span<const SkeletonPassedEvent> passed = rig.animator.Advance(kQuarter);
        ASSERT_EQ(passed.size(), 2u);
        EXPECT_EQ(passed[0].track, 0u);
        EXPECT_EQ(passed[1].track, second);
    }

    TEST(SkeletonAnimatorTest, AStepAllocatesNothingEvenWithTracksFadesAndEvents) {
        Rig rig(MakeArmSkeleton());
        const uint32_t second = rig.animator.AddTrack();
        const Vector<PoolString> hand = Names({"hand"});
        rig.animator.SetTrackMask(second, AsSpan(hand));
        rig.animator.Play(0, MakePlayback(ArmSkeleton::kWaveClip));
        rig.animator.Play(second, MakePlayback(ArmSkeleton::kIdleClip));
        ExpectNoAllocations([&] {
            for (int i = 0; i < 16; ++i) {
                rig.animator.Advance(0.1875f);
                rig.animator.Evaluate();
                if (i == 4) {
                    rig.animator.Play(0, MakePlayback(ArmSkeleton::kIdleClip, 1.0f));
                }
                if (i == 6) {
                    rig.animator.Play(0, MakePlayback(ArmSkeleton::kWaveClip, 1.0f));
                }
                if (i == 9) {
                    rig.animator.Stop(second, 0.5f);
                }
            }
        });
    }

}  // namespace BECore::Tests
