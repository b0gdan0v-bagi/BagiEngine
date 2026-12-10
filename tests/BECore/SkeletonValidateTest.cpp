#include <BECore/Format/Format.h>
#include <BECore/Skeleton2D/SkeletonValidate.h>
#include <BECore/SkeletonTest/SkeletonTestData.h>
#include <Common/Printers.h>
#include <cmath>
#include <gtest/gtest.h>
#include <limits>

namespace BECore::Tests {

    namespace {

        constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();
        constexpr float kInfinity = std::numeric_limits<float>::infinity();

        /// The refusal is a sentence that names what is wrong: @p fragment is the part the test pins
        void ExpectRefused(const SkeletonData& data, const char* fragment) {
            const std::expected<void, String> result = ValidateSkeleton(data);
            ASSERT_FALSE(result.has_value()) << "accepted, wanted a refusal naming '" << fragment << "'";
            EXPECT_NE(result.error().find(fragment), String::npos) << "the refusal was: " << result.error().c_str();
        }

        void ExpectAccepted(const SkeletonData& data) {
            const std::expected<void, String> result = ValidateSkeleton(data);
            EXPECT_TRUE(result.has_value()) << (result ? "" : result.error().c_str());
        }

        // The parts of the good skeleton the cases break
        SkeletonAttachment& Plate(SkeletonData& data) {
            return data.skins[0].entries[0].attachment;
        }
        SkeletonAttachment& Region(SkeletonData& data) {
            return data.skins[0].entries[1].attachment;
        }
        SkeletonAttachment& WeightedMesh(SkeletonData& data) {
            return data.skins[0].entries[2].attachment;
        }
        SkeletonClip& Wave(SkeletonData& data) {
            return data.clips[ArmSkeleton::kWaveClip];
        }
        Vector<SkeletonKey>& ElbowRotate(SkeletonData& data) {
            return Wave(data).boneTimelines[0].rotate;
        }
        Vector<SkeletonKey>& ArmColor(SkeletonData& data) {
            return Wave(data).slotTimelines[0].color;
        }

        PoolString NumberedName(size_t number) {
            return PoolString::Intern(Format("n{}", number));
        }

    }  // namespace

    TEST(SkeletonValidateTest, TheHelperSkeletonIsAccepted) {
        ExpectAccepted(MakeArmSkeleton());
    }

    TEST(SkeletonValidateTest, ASkeletonWithOnlyADefaultSkinIsAccepted) {
        SkeletonData data;
        data.skins.resize(1);
        data.skins[0].name = "default"_intern;
        ExpectAccepted(data);
    }

    TEST(SkeletonValidateTest, TheLimitsThemselvesAreAccepted) {
        SkeletonData data = MakeArmSkeleton();
        data.bones.resize(SkeletonLimits::kMaxBones);
        for (size_t i = 3; i < data.bones.size(); ++i) {
            data.bones[i].name = NumberedName(i);
            data.bones[i].parent = static_cast<int32_t>(i - 1);
        }
        data.slots[0].name = PoolString::Intern(String(SkeletonLimits::kMaxNameBytes, 'x'));
        ExpectAccepted(data);
    }

    // ---- limits

    TEST(SkeletonValidateTest, TooManyBonesAreRefused) {
        SkeletonData data = MakeArmSkeleton();
        data.bones.resize(SkeletonLimits::kMaxBones + 1);
        ExpectRefused(data, "257 bones");
    }

    TEST(SkeletonValidateTest, TooManySlotsAreRefused) {
        SkeletonData data = MakeArmSkeleton();
        data.slots.resize(SkeletonLimits::kMaxSlots + 1);
        ExpectRefused(data, "513 slots");
    }

    TEST(SkeletonValidateTest, TooManySkinsAreRefused) {
        SkeletonData data = MakeArmSkeleton();
        data.skins.resize(SkeletonLimits::kMaxSkins + 1);
        ExpectRefused(data, "65 skins");
    }

    TEST(SkeletonValidateTest, TooManyClipsAreRefused) {
        SkeletonData data = MakeArmSkeleton();
        data.clips.resize(SkeletonLimits::kMaxClips + 1);
        ExpectRefused(data, "257 clips");
    }

    TEST(SkeletonValidateTest, TooManyKeysInTheFileAreRefused) {
        SkeletonData data = MakeArmSkeleton();
        Wave(data).drawOrder.resize(SkeletonLimits::kMaxKeys);
        ExpectRefused(data, "keys, the limit is");
    }

    TEST(SkeletonValidateTest, AClipWithTooManyEventsIsRefusedAndTheLimitItselfIsAccepted) {
        SkeletonData data = MakeArmSkeleton();
        SkeletonClipEvent event;
        event.name = "step"_intern;
        Wave(data).events.assign(SkeletonLimits::kMaxEvents, event);
        ExpectAccepted(data);

        Wave(data).events.push_back(event);
        ExpectRefused(data, Format("clip 0: {} events, the limit is {}", SkeletonLimits::kMaxEvents + 1, SkeletonLimits::kMaxEvents).c_str());
    }

    TEST(SkeletonValidateTest, AMeshOverTheVertexLimitIsRefused) {
        SkeletonData data = MakeArmSkeleton();
        SkeletonAttachment& plate = Plate(data);
        plate.uvs.assign(2 * (SkeletonLimits::kMaxMeshVertices + 1), 0.0f);
        plate.positions = plate.uvs;
        ExpectRefused(data, "4097 vertices");
    }

    TEST(SkeletonValidateTest, AVertexWithMoreInfluencesThanTheLimitIsRefused) {
        SkeletonData data = MakeArmSkeleton();
        SkeletonAttachment& mesh = WeightedMesh(data);
        mesh.influenceCounts[0] = 5;
        ExpectRefused(data, "vertex 0 has 5 influences");
    }

    TEST(SkeletonValidateTest, ANameOverTheLimitIsRefused) {
        SkeletonData data = MakeArmSkeleton();
        data.bones[1].name = PoolString::Intern(String(SkeletonLimits::kMaxNameBytes + 1, 'x'));
        ExpectRefused(data, "name of 65 bytes");
    }

    TEST(SkeletonValidateTest, AnEventStringOverTheLimitIsRefused) {
        SkeletonData data = MakeArmSkeleton();
        Wave(data).events[0].stringValue.assign(SkeletonLimits::kMaxNameBytes + 1, 'x');
        ExpectRefused(data, "the string is 65 bytes");
    }

    // ---- skins and names

    TEST(SkeletonValidateTest, NoDefaultSkinIsRefused) {
        SkeletonData data = MakeArmSkeleton();
        data.skins.clear();
        ExpectRefused(data, "no default skin");
    }

    TEST(SkeletonValidateTest, AnEmptyNameIsRefused) {
        SkeletonData bone = MakeArmSkeleton();
        bone.bones[2].name = PoolString{};
        ExpectRefused(bone, "the bone has no name");

        SkeletonData slot = MakeArmSkeleton();
        slot.slots[0].name = PoolString{};
        ExpectRefused(slot, "the slot has no name");

        SkeletonData skin = MakeArmSkeleton();
        skin.skins[1].name = PoolString{};
        ExpectRefused(skin, "the skin has no name");

        SkeletonData clip = MakeArmSkeleton();
        clip.clips[1].name = PoolString{};
        ExpectRefused(clip, "the clip has no name");

        SkeletonData attachment = MakeArmSkeleton();
        Region(attachment).name = PoolString{};
        ExpectRefused(attachment, "the attachment has no name");

        SkeletonData event = MakeArmSkeleton();
        Wave(event).events[1].name = PoolString{};
        ExpectRefused(event, "the event has no name");
    }

    TEST(SkeletonValidateTest, ARepeatedNameIsRefused) {
        SkeletonData bone = MakeArmSkeleton();
        bone.bones[2].name = bone.bones[0].name;
        ExpectRefused(bone, "the bone 'shoulder' is there twice");

        SkeletonData slot = MakeArmSkeleton();
        slot.slots[2].name = slot.slots[1].name;
        ExpectRefused(slot, "the slot 'arm' is there twice");

        SkeletonData skin = MakeArmSkeleton();
        skin.skins[1].name = skin.skins[0].name;
        ExpectRefused(skin, "the skin 'default' is there twice");

        SkeletonData clip = MakeArmSkeleton();
        clip.clips[1].name = clip.clips[0].name;
        ExpectRefused(clip, "the clip 'wave' is there twice");
    }

    TEST(SkeletonValidateTest, ARepeatedAttachmentNameOnOneSlotOfOneSkinIsRefused) {
        SkeletonData data = MakeArmSkeleton();
        SkeletonSkinEntry again = data.skins[0].entries[1];
        again.attachment.sprite = "Other"_intern;
        data.skins[0].entries.push_back(again);
        ExpectRefused(data, "the attachment 'armSprite' of the slot 1 is there twice");
    }

    TEST(SkeletonValidateTest, TheSameNamesInOtherPlacesAreAccepted) {
        SkeletonData data = MakeArmSkeleton();
        // Another slot of the same skin, and another skin: the gold skin already names `armSprite` as the default one does
        SkeletonSkinEntry elsewhere = data.skins[0].entries[1];
        elsewhere.slot = 0;
        data.skins[0].entries.push_back(elsewhere);
        // Event names may repeat
        Wave(data).events[1].name = Wave(data).events[0].name;
        ExpectAccepted(data);
    }

    TEST(SkeletonValidateTest, TheSentenceCutsTheTextOfTheFile) {
        SkeletonData data = MakeArmSkeleton();
        const PoolString hostile = PoolString::Intern("a\nb\rc" + String(SkeletonLimits::kMaxNameBytes - 5, 'x'));
        data.bones[0].name = hostile;
        data.bones[1].name = hostile;
        const std::expected<void, String> result = ValidateSkeleton(data);
        ASSERT_FALSE(result.has_value());
        EXPECT_EQ(result.error().find('\n'), String::npos);
        EXPECT_EQ(result.error().find('\r'), String::npos);
    }

    // ---- indices

    TEST(SkeletonValidateTest, AParentThatDoesNotComeBeforeTheBoneIsRefused) {
        SkeletonData self = MakeArmSkeleton();
        self.bones[1].parent = 1;
        ExpectRefused(self, "does not come before the bone");

        SkeletonData later = MakeArmSkeleton();
        later.bones[0].parent = 2;
        ExpectRefused(later, "does not come before the bone");

        SkeletonData negative = MakeArmSkeleton();
        negative.bones[2].parent = -2;
        ExpectRefused(negative, "does not come before the bone");
    }

    TEST(SkeletonValidateTest, ASlotOnAMissingBoneIsRefused) {
        SkeletonData data = MakeArmSkeleton();
        data.slots[1].bone = 3;
        ExpectRefused(data, "the bone 3 does not exist");
        data.slots[1].bone = -1;
        ExpectRefused(data, "the bone -1 does not exist");
    }

    TEST(SkeletonValidateTest, ASkinEntryOnAMissingSlotIsRefused) {
        SkeletonData data = MakeArmSkeleton();
        data.skins[1].entries[0].slot = 3;
        ExpectRefused(data, "the slot 3, which does not exist");
    }

    TEST(SkeletonValidateTest, ATimelineOnAMissingBoneIsRefused) {
        SkeletonData data = MakeArmSkeleton();
        Wave(data).boneTimelines[1].bone = 7;
        ExpectRefused(data, "the bone 7 does not exist");
    }

    TEST(SkeletonValidateTest, ATimelineOnAMissingSlotIsRefused) {
        SkeletonData data = MakeArmSkeleton();
        Wave(data).slotTimelines[0].slot = -1;
        ExpectRefused(data, "the slot -1 does not exist");
    }

    // ---- attachments

    TEST(SkeletonValidateTest, AMeshWithoutUvsIsRefused) {
        SkeletonData data = MakeArmSkeleton();
        Plate(data).uvs.clear();
        ExpectRefused(data, "a mesh needs uvs in pairs");
    }

    TEST(SkeletonValidateTest, AnOddNumberOfUvsIsRefused) {
        SkeletonData data = MakeArmSkeleton();
        Plate(data).uvs.push_back(0.0f);
        ExpectRefused(data, "a mesh needs uvs in pairs");
    }

    TEST(SkeletonValidateTest, TrianglesThatAreNotAMultipleOfThreeAreRefused) {
        SkeletonData data = MakeArmSkeleton();
        Plate(data).triangles.pop_back();
        ExpectRefused(data, "not a list of triangles");
    }

    TEST(SkeletonValidateTest, ATriangleOutOfRangeIsRefused) {
        SkeletonData data = MakeArmSkeleton();
        Plate(data).triangles[5] = 4;
        ExpectRefused(data, "names the vertex 4, the mesh has 4");
        Plate(data).triangles[5] = -1;
        ExpectRefused(data, "names the vertex -1");
    }

    TEST(SkeletonValidateTest, PositionsThatDifferFromTheUvsInSizeAreRefused) {
        SkeletonData data = MakeArmSkeleton();
        Plate(data).positions.resize(6);
        ExpectRefused(data, "6 position numbers for 8 uv numbers");
    }

    TEST(SkeletonValidateTest, InfluencesOnAMeshWithoutCountsAreRefused) {
        SkeletonData data = MakeArmSkeleton();
        Plate(data).influences.push_back(MakeInfluence(0, 0.0f, 0.0f, 1.0f));
        ExpectRefused(data, "has influences");
    }

    TEST(SkeletonValidateTest, AWeightedMeshWithPositionsIsRefused) {
        SkeletonData data = MakeArmSkeleton();
        WeightedMesh(data).positions = {0.0f, 0.0f};
        ExpectRefused(data, "a weighted mesh has positions");
    }

    TEST(SkeletonValidateTest, AnInfluenceCountOfZeroIsRefused) {
        SkeletonData data = MakeArmSkeleton();
        WeightedMesh(data).influenceCounts[1] = 0;
        ExpectRefused(data, "vertex 1 has 0 influences");
    }

    TEST(SkeletonValidateTest, InfluenceCountsThatDoNotAddUpToTheInfluencesAreRefused) {
        SkeletonData fewer = MakeArmSkeleton();
        WeightedMesh(fewer).influences.pop_back();
        ExpectRefused(fewer, "add up to more than");

        SkeletonData more = MakeArmSkeleton();
        WeightedMesh(more).influences.push_back(MakeInfluence(1, 0.0f, 0.0f, 1.0f));
        ExpectRefused(more, "not to the 7 influences");
    }

    TEST(SkeletonValidateTest, InfluenceCountsOfAnotherLengthThanTheVerticesAreRefused) {
        SkeletonData data = MakeArmSkeleton();
        WeightedMesh(data).influenceCounts.pop_back();
        ExpectRefused(data, "3 influence counts for 4 vertices");
    }

    TEST(SkeletonValidateTest, AnInfluenceOnAMissingBoneIsRefused) {
        SkeletonData data = MakeArmSkeleton();
        WeightedMesh(data).influences[3].bone = 3;
        ExpectRefused(data, "vertex 2 has the bone 3");
    }

    TEST(SkeletonValidateTest, WeightsThatAreNotFiniteAreRefused) {
        SkeletonData data = MakeArmSkeleton();
        WeightedMesh(data).influences[2].weight = kNaN;
        ExpectRefused(data, "vertex 2 has a value that is not a finite number");
    }

    TEST(SkeletonValidateTest, WeightsThatDoNotAddUpToOneAreRefused) {
        SkeletonData data = MakeArmSkeleton();
        WeightedMesh(data).influences[3].weight = 0.5f;
        ExpectRefused(data, "the weights of vertex 2 add up to");
    }

    TEST(SkeletonValidateTest, WeightsWithinTheToleranceAreAccepted) {
        SkeletonData data = MakeArmSkeleton();
        WeightedMesh(data).influences[3].weight = 0.75f + SkeletonLimits::kWeightSumTolerance / 2.0f;
        ExpectAccepted(data);
    }

    TEST(SkeletonValidateTest, ARegionWithMeshDataIsRefused) {
        SkeletonData data = MakeArmSkeleton();
        Region(data).uvs = {0.0f, 0.0f};
        ExpectRefused(data, "a region has mesh data");
    }

    TEST(SkeletonValidateTest, AnUnknownKindIsRefused) {
        SkeletonData data = MakeArmSkeleton();
        Region(data).kind = static_cast<SkeletonAttachmentKind>(9);
        ExpectRefused(data, "the kind is not one of the known ones");
    }

    TEST(SkeletonValidateTest, AnUnknownInheritModeBlendModeOrCurveIsRefused) {
        SkeletonData inherit = MakeArmSkeleton();
        inherit.bones[0].inherit = static_cast<SkeletonInherit>(9);
        ExpectRefused(inherit, "the inherit mode");

        SkeletonData blend = MakeArmSkeleton();
        blend.slots[0].blend = static_cast<BlendMode>(9);
        ExpectRefused(blend, "the blend mode");

        SkeletonData curve = MakeArmSkeleton();
        ElbowRotate(curve)[0].curve = static_cast<SkeletonCurve>(9);
        ExpectRefused(curve, "the curve is not one of the known ones");
    }

    // ---- floats

    TEST(SkeletonValidateTest, ABoneValueThatIsNotFiniteIsRefused) {
        SkeletonData data = MakeArmSkeleton();
        data.bones[1].shearY = kInfinity;
        ExpectRefused(data, "bone 1 'elbow': a value is not a finite number");
    }

    TEST(SkeletonValidateTest, AnAttachmentValueThatIsNotFiniteIsRefused) {
        SkeletonData region = MakeArmSkeleton();
        Region(region).width = kNaN;
        ExpectRefused(region, "a value is not a finite number");

        SkeletonData uv = MakeArmSkeleton();
        Plate(uv).uvs[3] = kNaN;
        ExpectRefused(uv, "a uv is not a finite number");

        SkeletonData position = MakeArmSkeleton();
        Plate(position).positions[0] = kInfinity;
        ExpectRefused(position, "a position is not a finite number");
    }

    TEST(SkeletonValidateTest, AKeyValueThatIsNotFiniteIsRefused) {
        SkeletonData time = MakeArmSkeleton();
        ElbowRotate(time)[1].time = kNaN;
        ExpectRefused(time, "the time is not a finite number");

        SkeletonData value = MakeArmSkeleton();
        ElbowRotate(value)[1].v0 = kNaN;
        ExpectRefused(value, "a value is not a finite number");

        SkeletonData control = MakeArmSkeleton();
        ElbowRotate(control)[1].cy2 = kInfinity;
        ExpectRefused(control, "a value is not a finite number");
    }

    TEST(SkeletonValidateTest, ADurationOutsideItsRangeIsRefused) {
        SkeletonData notFinite = MakeArmSkeleton();
        Wave(notFinite).duration = kInfinity;
        ExpectRefused(notFinite, "the duration");

        SkeletonData negative = MakeArmSkeleton();
        Wave(negative).duration = -1.0f;
        ExpectRefused(negative, "the duration");

        SkeletonData tooLong = MakeArmSkeleton();
        Wave(tooLong).duration = SkeletonLimits::kMaxDuration + 1.0f;
        ExpectRefused(tooLong, "the duration");
    }

    TEST(SkeletonValidateTest, AnEventValueThatIsNotFiniteIsRefused) {
        SkeletonData time = MakeArmSkeleton();
        Wave(time).events[0].time = kNaN;
        ExpectRefused(time, "event 0 'step': the time");

        SkeletonData value = MakeArmSkeleton();
        Wave(value).events[0].floatValue = kNaN;
        ExpectRefused(value, "the float value is not a finite number");
    }

    // ---- times

    TEST(SkeletonValidateTest, KeyTimesThatDoNotRiseAreRefused) {
        SkeletonData equal = MakeArmSkeleton();
        ElbowRotate(equal)[1].time = 0.0f;
        ExpectRefused(equal, "does not come after the time 0");

        SkeletonData backward = MakeArmSkeleton();
        ElbowRotate(backward)[2].time = 0.25f;
        ExpectRefused(backward, "does not come after the time 0.5");
    }

    TEST(SkeletonValidateTest, AKeyTimeOutsideTheClipIsRefused) {
        SkeletonData before = MakeArmSkeleton();
        ElbowRotate(before)[0].time = -0.5f;
        ExpectRefused(before, "outside the clip's 0 to 1");

        SkeletonData after = MakeArmSkeleton();
        ElbowRotate(after)[2].time = 1.5f;
        ExpectRefused(after, "outside the clip's 0 to 1");
    }

    TEST(SkeletonValidateTest, TheTimesOfTheOtherTimelinesFollowTheSameRule) {
        SkeletonData attachment = MakeArmSkeleton();
        Wave(attachment).slotTimelines[0].attachment[1].time = 2.0f;
        ExpectRefused(attachment, "slot timeline 0: attachment: key 1");

        SkeletonData order = MakeArmSkeleton();
        Wave(order).drawOrder[1].time = 0.5f;
        ExpectRefused(order, "draw order key 1");
    }

    TEST(SkeletonValidateTest, AnEventTimeOutsideTheClipIsRefused) {
        SkeletonData data = MakeArmSkeleton();
        Wave(data).events[1].time = 1.5f;
        ExpectRefused(data, "event 1 'land': the time is not a number from 0 to 1");
    }

    TEST(SkeletonValidateTest, EventsMayComeInAnyOrder) {
        SkeletonData data = MakeArmSkeleton();
        std::swap(Wave(data).events[0], Wave(data).events[1]);
        ExpectAccepted(data);
    }

    // ---- curves, colours, draw order

    TEST(SkeletonValidateTest, ABezierControlTimeOutsideZeroToOneIsRefused) {
        SkeletonData high = MakeArmSkeleton();
        ElbowRotate(high)[1].cx1 = 1.5f;
        ExpectRefused(high, "a bezier control has its time outside 0 to 1");

        SkeletonData low = MakeArmSkeleton();
        ElbowRotate(low)[1].cx2 = -0.25f;
        ExpectRefused(low, "a bezier control has its time outside 0 to 1");
    }

    TEST(SkeletonValidateTest, TheControlsOfAKeyThatIsNotABezierAreNotChecked) {
        SkeletonData data = MakeArmSkeleton();
        ElbowRotate(data)[0].cx1 = 7.0f;
        ExpectAccepted(data);
    }

    TEST(SkeletonValidateTest, TheControlValueMayLeaveZeroToOne) {
        SkeletonData data = MakeArmSkeleton();
        ElbowRotate(data)[1].cy1 = -2.0f;
        ElbowRotate(data)[1].cy2 = 3.0f;
        ExpectAccepted(data);
    }

    TEST(SkeletonValidateTest, AColourChannelOutsideZeroTo255IsRefused) {
        SkeletonData high = MakeArmSkeleton();
        ArmColor(high)[0].v1 = 256.0f;
        ExpectRefused(high, "the colour channel 256 is outside 0 to 255");

        SkeletonData low = MakeArmSkeleton();
        ArmColor(low)[1].v3 = -1.0f;
        ExpectRefused(low, "the colour channel -1 is outside 0 to 255");
    }

    TEST(SkeletonValidateTest, ADrawOrderThatIsNotAPermutationIsRefused) {
        SkeletonData size = MakeArmSkeleton();
        Wave(size).drawOrder[0].order = {2, 1};
        ExpectRefused(size, "the order lists 2 slots of 3");

        SkeletonData repeat = MakeArmSkeleton();
        Wave(repeat).drawOrder[0].order = {2, 1, 1};
        ExpectRefused(repeat, "the order names the slot 1 twice");

        SkeletonData range = MakeArmSkeleton();
        Wave(range).drawOrder[0].order = {2, 1, 3};
        ExpectRefused(range, "the order names the slot 3, which does not exist");
    }

    TEST(SkeletonValidateTest, AnEmptyDrawOrderIsTheSetupOrder) {
        SkeletonData data = MakeArmSkeleton();
        ASSERT_TRUE(Wave(data).drawOrder[1].order.empty());
        ExpectAccepted(data);
    }

}  // namespace BECore::Tests
