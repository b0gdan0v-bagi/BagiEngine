#include <BECore/Skeleton2D/SkeletonCurve.h>
#include <BECore/Skeleton2D/SkeletonSampler.h>
#include <BECore/SkeletonTest/SkeletonTestData.h>
#include <Common/AllocCheck.h>
#include <cmath>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr float kTolerance = 1e-5f;
        constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();

        const SkeletonClip& Wave(const SkeletonData& data) {
            return data.clips[ArmSkeleton::kWaveClip];
        }

        /// A skeleton of one bone at the setup values given, and a slot on it
        SkeletonData MakeOneBone(float rotation = 0.0f, float scale = 1.0f) {
            SkeletonData data;
            data.bones.resize(1);
            data.bones[0].name = "bone"_intern;
            data.bones[0].rotation = rotation;
            data.bones[0].scaleX = scale;
            data.bones[0].scaleY = scale;
            data.slots.resize(1);
            data.slots[0].name = "slot"_intern;
            data.slots[0].attachment = "first"_intern;
            data.skins.resize(1);
            return data;
        }

        SkeletonBoneTimeline MakeRotateTimeline(Vector<SkeletonKey> keys) {
            SkeletonBoneTimeline timeline;
            timeline.rotate = eastl::move(keys);
            return timeline;
        }

        SkeletonClip MakeClip(float duration) {
            SkeletonClip clip;
            clip.name = "clip"_intern;
            clip.duration = duration;
            return clip;
        }

        SkeletonClipEvent MakeEvent(float time) {
            SkeletonClipEvent event;
            event.name = "event"_intern;
            event.time = time;
            return event;
        }

        /// A clip whose events are at @p times, in this order of the file
        SkeletonClip MakeEventClip(std::initializer_list<float> times) {
            SkeletonClip clip = MakeClip(1.0f);
            for (const float time : times) {
                clip.events.push_back(MakeEvent(time));
            }
            return clip;
        }

        Vector<uint32_t> Collect(const SkeletonClip& clip, float from, float to, bool includeStart) {
            Vector<uint32_t> out;
            CollectClipEvents(clip, from, to, includeStart, out);
            return out;
        }

    }  // namespace

    TEST(SkeletonSamplerTest, ALinearSegmentMixesByTime) {
        const SkeletonData data = MakeArmSkeleton();
        SkeletonPose pose(data);
        SampleClip(data, Wave(data), 0.25f, pose, 1.0f);
        // The elbow's scale goes (1, 1) to (2, 0.5) over one second
        EXPECT_FLOAT_EQ(pose.Locals()[ArmSkeleton::kElbow].scaleX, 1.25f);
        EXPECT_FLOAT_EQ(pose.Locals()[ArmSkeleton::kElbow].scaleY, 0.875f);
        // The hand's shear goes (0, 0) to (8, 4)
        EXPECT_FLOAT_EQ(pose.Locals()[ArmSkeleton::kHand].shearX, 2.0f);
        EXPECT_FLOAT_EQ(pose.Locals()[ArmSkeleton::kHand].shearY, 1.0f);
    }

    TEST(SkeletonSamplerTest, ASteppedSegmentHoldsItsFirstValueUntilTheNextKey) {
        const SkeletonData data = MakeArmSkeleton();
        SkeletonPose pose(data);
        // The first key of the hand's translation is stepped (0, 0), the next one at 0.5 is (4, 2)
        SampleClip(data, Wave(data), 0.4375f, pose, 1.0f);
        EXPECT_EQ(pose.Locals()[ArmSkeleton::kHand].x, 10.0f);
        EXPECT_EQ(pose.Locals()[ArmSkeleton::kHand].y, 0.0f);
        SampleClip(data, Wave(data), 0.5f, pose, 1.0f);
        EXPECT_EQ(pose.Locals()[ArmSkeleton::kHand].x, 14.0f);
        EXPECT_EQ(pose.Locals()[ArmSkeleton::kHand].y, 2.0f);
        // The key at 0.5 is linear: half way to (0, 0) at 0.75
        SampleClip(data, Wave(data), 0.75f, pose, 1.0f);
        EXPECT_EQ(pose.Locals()[ArmSkeleton::kHand].x, 12.0f);
        EXPECT_EQ(pose.Locals()[ArmSkeleton::kHand].y, 1.0f);
    }

    TEST(SkeletonSamplerTest, ABezierSegmentEasesTheProgress) {
        // Controls on the line x = s make the progress of time the curve's own parameter; y then is the cubic of cy1 = 0 and cy2 = 1.
        // At s = 1/4: 3 * (3/4)^2 * (1/4) * 0 + 3 * (3/4) * (1/4)^2 * 1 + (1/4)^3 = 5/32, written down by hand
        SkeletonData data = MakeOneBone();
        SkeletonClip clip = MakeClip(1.0f);
        SkeletonKey from = MakeKey(0.0f, 0.0f, 0.0f, SkeletonCurve::Bezier);
        from.cx1 = 1.0f / 3.0f;
        from.cx2 = 2.0f / 3.0f;
        from.cy1 = 0.0f;
        from.cy2 = 1.0f;
        clip.boneTimelines = {MakeRotateTimeline({from, MakeKey(1.0f, 100.0f)})};
        data.clips = {clip};
        SkeletonPose pose(data);

        SampleClip(data, data.clips[0], 0.25f, pose, 1.0f);
        EXPECT_NEAR(pose.Locals()[0].rotation, 15.625f, 1e-4f);
        SampleClip(data, data.clips[0], 0.5f, pose, 1.0f);
        EXPECT_NEAR(pose.Locals()[0].rotation, 50.0f, 1e-4f);
    }

    TEST(SkeletonSamplerTest, TheBezierOfTheHelperClipIsHalfWayAtHalfTheProgress) {
        // Controls (0.25, 0) and (0.75, 1) are symmetric: half the time is half the progress, and the elbow turns 32 degrees by 0.5
        const SkeletonData data = MakeArmSkeleton();
        SkeletonPose pose(data);
        SampleClip(data, Wave(data), 0.25f, pose, 1.0f);
        EXPECT_NEAR(pose.Locals()[ArmSkeleton::kElbow].rotation, 16.0f, 1e-4f);
    }

    TEST(SkeletonSamplerTest, TheCurvesKeepTheirEndPointsExactly) {
        for (const SkeletonCurve curve : {SkeletonCurve::Linear, SkeletonCurve::Stepped, SkeletonCurve::Bezier}) {
            SkeletonKey key = MakeKey(0.0f, 0.0f);
            key.curve = curve;
            key.cx1 = 0.9f;
            key.cy1 = -3.0f;
            key.cx2 = 0.1f;
            key.cy2 = 7.0f;
            EXPECT_EQ(EvaluateCurve(key, 0.0f), 0.0f);
            EXPECT_EQ(EvaluateCurve(key, 1.0f), 1.0f);
        }
        SkeletonKey stepped = MakeKey(0.0f, 0.0f, 0.0f, SkeletonCurve::Stepped);
        EXPECT_EQ(EvaluateCurve(stepped, 0.999f), 0.0f);
        EXPECT_EQ(EvaluateCurve(MakeKey(0.0f, 0.0f), 0.3f), 0.3f);
    }

    TEST(SkeletonSamplerTest, ABezierThatEasesInStaysBelowTheLine) {
        SkeletonKey key = MakeKey(0.0f, 0.0f, 0.0f, SkeletonCurve::Bezier);
        key.cx1 = 0.5f;
        key.cy1 = 0.0f;
        key.cx2 = 1.0f;
        key.cy2 = 0.5f;
        float previous = 0.0f;
        for (int step = 1; step < 10; ++step) {
            const float progress = static_cast<float>(step) / 10.0f;
            const float eased = EvaluateCurve(key, progress);
            EXPECT_LT(eased, progress);
            EXPECT_GT(eased, previous);
            previous = eased;
        }
    }

    TEST(SkeletonSamplerTest, TheValueAtAKeyTimeIsExactlyTheKeysValue) {
        const SkeletonData data = MakeArmSkeleton();
        SkeletonPose pose(data);
        SampleClip(data, Wave(data), 0.0f, pose, 1.0f);
        EXPECT_EQ(pose.Locals()[ArmSkeleton::kElbow].rotation, 0.0f);
        EXPECT_EQ(pose.Locals()[ArmSkeleton::kElbow].scaleX, 1.0f);
        SampleClip(data, Wave(data), 0.5f, pose, 1.0f);
        EXPECT_EQ(pose.Locals()[ArmSkeleton::kElbow].rotation, 32.0f);
        SampleClip(data, Wave(data), 1.0f, pose, 1.0f);
        EXPECT_EQ(pose.Locals()[ArmSkeleton::kElbow].rotation, 0.0f);
        EXPECT_EQ(pose.Locals()[ArmSkeleton::kElbow].scaleX, 2.0f);
        EXPECT_EQ(pose.Locals()[ArmSkeleton::kElbow].scaleY, 0.5f);
    }

    TEST(SkeletonSamplerTest, BeforeTheFirstKeyAndAfterTheLastTheEndKeysHold) {
        SkeletonData data = MakeOneBone();
        SkeletonClip clip = MakeClip(4.0f);
        clip.boneTimelines = {MakeRotateTimeline({MakeKey(1.0f, 10.0f), MakeKey(2.0f, 30.0f)})};
        data.clips = {clip};
        SkeletonPose pose(data);
        SampleClip(data, data.clips[0], 0.5f, pose, 1.0f);
        EXPECT_EQ(pose.Locals()[0].rotation, 10.0f);
        SampleClip(data, data.clips[0], 3.0f, pose, 1.0f);
        EXPECT_EQ(pose.Locals()[0].rotation, 30.0f);
    }

    TEST(SkeletonSamplerTest, OneKeyIsAConstant) {
        SkeletonData data = MakeOneBone();
        SkeletonClip clip = MakeClip(2.0f);
        clip.boneTimelines = {MakeRotateTimeline({MakeKey(1.0f, 12.0f)})};
        data.clips = {clip};
        SkeletonPose pose(data);
        for (const float time : {0.0f, 1.0f, 2.0f}) {
            SampleClip(data, data.clips[0], time, pose, 1.0f);
            EXPECT_EQ(pose.Locals()[0].rotation, 12.0f);
        }
    }

    TEST(SkeletonSamplerTest, ARotationAddsToTheSetupAndAScaleMultipliesIt) {
        SkeletonData data = MakeOneBone(30.0f, 2.0f);
        SkeletonClip clip = MakeClip(1.0f);
        SkeletonBoneTimeline timeline = MakeRotateTimeline({MakeKey(0.0f, 10.0f)});
        timeline.scale = {MakeKey(0.0f, 3.0f, 0.5f)};
        timeline.translate = {MakeKey(0.0f, 4.0f, 5.0f)};
        clip.boneTimelines = {timeline};
        data.bones[0].x = 100.0f;
        data.clips = {clip};
        SkeletonPose pose(data);
        SampleClip(data, data.clips[0], 0.0f, pose, 1.0f);
        EXPECT_EQ(pose.Locals()[0].rotation, 40.0f);
        EXPECT_EQ(pose.Locals()[0].scaleX, 6.0f);
        EXPECT_EQ(pose.Locals()[0].scaleY, 1.0f);
        EXPECT_EQ(pose.Locals()[0].x, 104.0f);
        EXPECT_EQ(pose.Locals()[0].y, 5.0f);
    }

    TEST(SkeletonSamplerTest, ARotationInsideAClipTurnsTheWayTheKeysSay) {
        SkeletonData data = MakeOneBone();
        SkeletonClip clip = MakeClip(1.0f);
        clip.boneTimelines = {MakeRotateTimeline({MakeKey(0.0f, 0.0f), MakeKey(1.0f, 350.0f)})};
        data.clips = {clip};
        SkeletonPose pose(data);
        SampleClip(data, data.clips[0], 0.5f, pose, 1.0f);
        // Not the short way of 10 degrees back: the author wrote the long turn
        EXPECT_EQ(pose.Locals()[0].rotation, 175.0f);
    }

    TEST(SkeletonSamplerTest, AHalfAlphaTurnsTheShorterWayAcrossZero) {
        SkeletonData data = MakeOneBone();
        SkeletonClip clip = MakeClip(1.0f);
        clip.boneTimelines = {MakeRotateTimeline({MakeKey(0.0f, 10.0f)})};
        data.clips = {clip};
        SkeletonPose pose(data);
        pose.Locals()[0].rotation = 350.0f;
        SampleClip(data, data.clips[0], 0.0f, pose, 0.5f);
        // 350 and 10 are 20 degrees apart: the middle is 0, which is 360 here
        EXPECT_NEAR(std::remainder(pose.Locals()[0].rotation, 360.0f), 0.0f, kTolerance);

        pose.Locals()[0].rotation = 10.0f;
        data.clips[0].boneTimelines[0].rotate[0].v0 = 350.0f;
        SampleClip(data, data.clips[0], 0.0f, pose, 0.25f);
        EXPECT_NEAR(pose.Locals()[0].rotation, 5.0f, kTolerance);
    }

    TEST(SkeletonSamplerTest, AHalfAlphaMixesTranslationLinearlyWithWhatThePoseHolds) {
        const SkeletonData data = MakeArmSkeleton();
        SkeletonPose pose(data);
        pose.Locals()[ArmSkeleton::kElbow].scaleX = 3.0f;
        SampleClip(data, Wave(data), 1.0f, pose, 0.5f);
        // The pose holds 3, the clip 2 at its end
        EXPECT_EQ(pose.Locals()[ArmSkeleton::kElbow].scaleX, 2.5f);
    }

    TEST(SkeletonSamplerTest, ANoAlphaOrAnAlphaThatIsNotANumberChangesNothing) {
        const SkeletonData data = MakeArmSkeleton();
        SkeletonPose pose(data);
        for (const float alpha : {0.0f, -1.0f, kNaN}) {
            SampleClip(data, Wave(data), 1.0f, pose, alpha);
        }
        EXPECT_EQ(pose.Locals()[ArmSkeleton::kElbow].scaleX, 1.0f);
        EXPECT_EQ(pose.Locals()[ArmSkeleton::kHand].shearX, 0.0f);
    }

    TEST(SkeletonSamplerTest, AnAlphaAboveOneReplacesLikeOne) {
        const SkeletonData data = MakeArmSkeleton();
        SkeletonPose pose(data);
        SampleClip(data, Wave(data), 1.0f, pose, 5.0f);
        EXPECT_EQ(pose.Locals()[ArmSkeleton::kElbow].scaleX, 2.0f);
    }

    TEST(SkeletonSamplerTest, ABoneWithoutATimelineIsLeftAsItWas) {
        const SkeletonData data = MakeArmSkeleton();
        SkeletonPose pose(data);
        pose.Locals()[ArmSkeleton::kShoulder].rotation = 77.0f;
        SampleClip(data, Wave(data), 0.5f, pose, 1.0f);
        EXPECT_EQ(pose.Locals()[ArmSkeleton::kShoulder].rotation, 77.0f);
        // And a channel without keys: the hand's rotation
        EXPECT_EQ(pose.Locals()[ArmSkeleton::kHand].rotation, 0.0f);
    }

    TEST(SkeletonSamplerTest, AColourIsMixedAsFloatsAndRoundedAndClamped) {
        const SkeletonData data = MakeArmSkeleton();
        SkeletonPose pose(data);
        SampleClip(data, Wave(data), 0.5f, pose, 1.0f);
        // Half way from (255, 255, 255, 255) to (0, 128, 64, 0): 127.5, 191.5, 159.5, 127.5 round up
        const Color color = pose.SlotColors()[ArmSkeleton::kArmSlot];
        EXPECT_EQ(color.r, 128);
        EXPECT_EQ(color.g, 192);
        EXPECT_EQ(color.b, 160);
        EXPECT_EQ(color.a, 128);

        SkeletonData over = MakeOneBone();
        SkeletonClip clip = MakeClip(1.0f);
        SkeletonSlotTimeline timeline;
        timeline.color = {MakeKey(0.0f, 300.0f, -5.0f)};
        clip.slotTimelines = {timeline};
        over.clips = {clip};
        SkeletonPose overPose(over);
        SampleClip(over, over.clips[0], 0.0f, overPose, 1.0f);
        EXPECT_EQ(overPose.SlotColors()[0].r, 255);
        EXPECT_EQ(overPose.SlotColors()[0].g, 0);
    }

    TEST(SkeletonSamplerTest, AHalfAlphaMixesTheColourWithWhatTheSlotHolds) {
        const SkeletonData data = MakeArmSkeleton();
        SkeletonPose pose(data);
        SampleClip(data, Wave(data), 1.0f, pose, 0.5f);
        // The slot holds (255, 128, 64, 255), the clip ends at (0, 128, 64, 0)
        const Color color = pose.SlotColors()[ArmSkeleton::kArmSlot];
        EXPECT_EQ(color.r, 128);
        EXPECT_EQ(color.g, 128);
        EXPECT_EQ(color.b, 64);
        EXPECT_EQ(color.a, 128);
    }

    TEST(SkeletonSamplerTest, TheAttachmentIsTheLastKeyAtOrBeforeTheTime) {
        const SkeletonData data = MakeArmSkeleton();
        SkeletonPose pose(data);
        SampleClip(data, Wave(data), 0.25f, pose, 1.0f);
        EXPECT_EQ(pose.SlotAttachments()[ArmSkeleton::kArmSlot], "armSprite"_intern);
        // The key at 0.5 has no name: the slot shows nothing from there on
        SampleClip(data, Wave(data), 0.5f, pose, 1.0f);
        EXPECT_TRUE(pose.SlotAttachments()[ArmSkeleton::kArmSlot].Empty());
        SampleClip(data, Wave(data), 1.0f, pose, 1.0f);
        EXPECT_TRUE(pose.SlotAttachments()[ArmSkeleton::kArmSlot].Empty());
        // The other slots have no timeline
        EXPECT_EQ(pose.SlotAttachments()[ArmSkeleton::kBackSlot], "plate"_intern);
    }

    TEST(SkeletonSamplerTest, BeforeTheFirstAttachmentKeyTheSetupAttachmentStays) {
        SkeletonData data = MakeOneBone();
        SkeletonClip clip = MakeClip(1.0f);
        SkeletonSlotTimeline timeline;
        timeline.attachment.resize(1);
        timeline.attachment[0].time = 0.5f;
        timeline.attachment[0].name = "second"_intern;
        clip.slotTimelines = {timeline};
        data.clips = {clip};
        SkeletonPose pose(data);
        SampleClip(data, data.clips[0], 0.25f, pose, 1.0f);
        EXPECT_EQ(pose.SlotAttachments()[0], "first"_intern);
        SampleClip(data, data.clips[0], 0.5f, pose, 1.0f);
        EXPECT_EQ(pose.SlotAttachments()[0], "second"_intern);
    }

    TEST(SkeletonSamplerTest, AnAttachmentAndADrawOrderSwitchFromHalfAnAlpha) {
        const SkeletonData data = MakeArmSkeleton();
        SkeletonPose pose(data);
        SampleClip(data, Wave(data), 0.5f, pose, 0.25f);
        EXPECT_EQ(pose.SlotAttachments()[ArmSkeleton::kArmSlot], "armSprite"_intern);
        EXPECT_EQ(pose.DrawOrder()[0], 0u);
        SampleClip(data, Wave(data), 0.5f, pose, 0.5f);
        EXPECT_TRUE(pose.SlotAttachments()[ArmSkeleton::kArmSlot].Empty());
        EXPECT_EQ(pose.DrawOrder()[0], 2u);
    }

    TEST(SkeletonSamplerTest, TheDrawOrderIsTheLastKeyAtOrBeforeTheTimeAndAnEmptyOneIsTheSetupOrder) {
        const SkeletonData data = MakeArmSkeleton();
        SkeletonPose pose(data);
        // The first key is at 0.5: before it the setup order stays
        SampleClip(data, Wave(data), 0.25f, pose, 1.0f);
        EXPECT_EQ(pose.DrawOrder()[0], 0u);
        SampleClip(data, Wave(data), 0.5f, pose, 1.0f);
        EXPECT_EQ(pose.DrawOrder()[0], 2u);
        EXPECT_EQ(pose.DrawOrder()[1], 1u);
        EXPECT_EQ(pose.DrawOrder()[2], 0u);
        SampleClip(data, Wave(data), 0.75f, pose, 1.0f);
        EXPECT_EQ(pose.DrawOrder()[0], 0u);
        EXPECT_EQ(pose.DrawOrder()[1], 1u);
        EXPECT_EQ(pose.DrawOrder()[2], 2u);
    }

    TEST(SkeletonSamplerTest, AMaskKeepsTheClipToTheBonesAndTheSlotsOnThem) {
        const SkeletonData data = MakeArmSkeleton();
        SkeletonPose pose(data);
        // Only the hand and the slot on it
        const bool mask[] = {false, false, true};
        SampleClip(data, Wave(data), 0.5f, pose, 1.0f, {.boneMask = Span<const bool>(mask)});
        EXPECT_EQ(pose.Locals()[ArmSkeleton::kElbow].rotation, 0.0f);
        EXPECT_EQ(pose.Locals()[ArmSkeleton::kHand].x, 14.0f);
        // The arm slot sits on the elbow
        EXPECT_EQ(pose.SlotAttachments()[ArmSkeleton::kArmSlot], "armSprite"_intern);
        EXPECT_EQ(pose.SlotColors()[ArmSkeleton::kArmSlot].r, 255);
        // The draw order is nobody's
        EXPECT_EQ(pose.DrawOrder()[0], 0u);

        const bool elbow[] = {false, true, false};
        SampleClip(data, Wave(data), 0.5f, pose, 1.0f, {.boneMask = Span<const bool>(elbow)});
        EXPECT_EQ(pose.Locals()[ArmSkeleton::kElbow].rotation, 32.0f);
        EXPECT_TRUE(pose.SlotAttachments()[ArmSkeleton::kArmSlot].Empty());
    }

    TEST(SkeletonSamplerTest, TheSharesTellWhichChannelsTheClipHadAValueFor) {
        const SkeletonData data = MakeArmSkeleton();
        SkeletonPose pose(data);
        SkeletonChannelShares shares(data);
        // At 0.25 the draw order has no key yet
        SampleClip(data, Wave(data), 0.25f, pose, 1.0f, {.shares = &shares});
        EXPECT_EQ(shares.bones[ArmSkeleton::kElbow].rotate, 1.0f);
        EXPECT_EQ(shares.bones[ArmSkeleton::kElbow].scale, 1.0f);
        EXPECT_EQ(shares.bones[ArmSkeleton::kElbow].translate, 0.0f);
        EXPECT_EQ(shares.bones[ArmSkeleton::kHand].translate, 1.0f);
        EXPECT_EQ(shares.bones[ArmSkeleton::kHand].shear, 1.0f);
        EXPECT_EQ(shares.bones[ArmSkeleton::kShoulder].rotate, 0.0f);
        EXPECT_EQ(shares.slots[ArmSkeleton::kArmSlot].color, 1.0f);
        EXPECT_EQ(shares.slots[ArmSkeleton::kArmSlot].attachment, 1.0f);
        EXPECT_EQ(shares.slots[ArmSkeleton::kBackSlot].color, 0.0f);
        EXPECT_EQ(shares.drawOrder, 0.0f);
        SampleClip(data, Wave(data), 0.5f, pose, 1.0f, {.shares = &shares});
        EXPECT_EQ(shares.drawOrder, 1.0f);
        shares.Clear();
        EXPECT_EQ(shares.drawOrder, 0.0f);
        EXPECT_EQ(shares.bones[ArmSkeleton::kElbow].rotate, 0.0f);
    }

    TEST(SkeletonSamplerTest, BlendingAPoseMovesEachChannelByItsShare) {
        const SkeletonData data = MakeArmSkeleton();
        SkeletonPose from(data);
        SkeletonPose to(data);
        to.Locals()[ArmSkeleton::kElbow].rotation = 40.0f;
        to.Locals()[ArmSkeleton::kElbow].x = 30.0f;
        to.Locals()[ArmSkeleton::kHand].rotation = 40.0f;
        to.DrawOrder()[0] = 2;
        to.DrawOrder()[2] = 0;
        SkeletonChannelShares alphas(data);
        alphas.bones[ArmSkeleton::kElbow].rotate = 0.5f;
        alphas.drawOrder = 1.0f;
        BlendPoseInto(from, to, alphas, 0.5f);
        EXPECT_EQ(from.Locals()[ArmSkeleton::kElbow].rotation, 10.0f);
        // A share of 0 leaves the channel
        EXPECT_EQ(from.Locals()[ArmSkeleton::kElbow].x, 10.0f);
        EXPECT_EQ(from.Locals()[ArmSkeleton::kHand].rotation, 0.0f);
        // 1 times a scale of 0.5 switches
        EXPECT_EQ(from.DrawOrder()[0], 2u);
        // From the 10 it has now, half way to 40
        BlendPoseInto(from, to, alphas, 1.0f);
        EXPECT_EQ(from.Locals()[ArmSkeleton::kElbow].rotation, 25.0f);
    }

    TEST(SkeletonSamplerTest, EventsComeInTimeOrderWithTiesInTheOrderOfTheFile) {
        const SkeletonClip clip = MakeEventClip({0.5f, 0.25f, 0.5f, 0.75f});
        const Vector<uint32_t> all = Collect(clip, 0.0f, 1.0f, false);
        ASSERT_EQ(all.size(), 4u);
        EXPECT_EQ(all[0], 1u);
        EXPECT_EQ(all[1], 0u);
        EXPECT_EQ(all[2], 2u);
        EXPECT_EQ(all[3], 3u);
    }

    TEST(SkeletonSamplerTest, TheIntervalIsOpenAtTheStartAndClosedAtTheEnd) {
        const SkeletonClip clip = MakeEventClip({0.0f, 0.5f, 1.0f});
        EXPECT_EQ(Collect(clip, 0.0f, 0.5f, false), (Vector<uint32_t>{1}));
        EXPECT_EQ(Collect(clip, 0.0f, 0.5f, true), (Vector<uint32_t>{0, 1}));
        EXPECT_EQ(Collect(clip, 0.5f, 1.0f, true), (Vector<uint32_t>{1, 2}));
        EXPECT_EQ(Collect(clip, 0.5f, 1.0f, false), (Vector<uint32_t>{2}));
        EXPECT_TRUE(Collect(clip, 0.5f, 0.5f, false).empty());
        EXPECT_EQ(Collect(clip, 0.5f, 0.5f, true), (Vector<uint32_t>{1}));
        EXPECT_TRUE(Collect(clip, 0.6f, 0.9f, true).empty());
    }

    TEST(SkeletonSamplerTest, EventsAreAppendedAndTheirSearchTakesNoMemoryInsideTheCapacity) {
        const SkeletonClip clip = MakeEventClip({0.75f, 0.5f, 0.25f});
        Vector<uint32_t> out = {42};
        out.reserve(8);
        ExpectNoAllocations([&] { CollectClipEvents(clip, 0.0f, 1.0f, false, out); });
        ASSERT_EQ(out.size(), 4u);
        EXPECT_EQ(out[0], 42u);
        EXPECT_EQ(out[1], 2u);
        EXPECT_EQ(out[2], 1u);
        EXPECT_EQ(out[3], 0u);
    }

    TEST(SkeletonSamplerTest, SamplingAllocatesNothing) {
        const SkeletonData data = MakeArmSkeleton();
        SkeletonPose pose(data);
        SkeletonChannelShares shares(data);
        const bool mask[] = {true, true, true};
        ExpectNoAllocations([&] {
            for (const float time : {0.0f, 0.3f, 0.5f, 0.9f, 1.0f}) {
                SampleClip(data, Wave(data), time, pose, 1.0f);
                SampleClip(data, Wave(data), time, pose, 0.5f, {.boneMask = Span<const bool>(mask), .shares = &shares});
            }
        });
    }

}  // namespace BECore::Tests
