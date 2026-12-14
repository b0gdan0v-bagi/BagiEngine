#include <BECore/Reflection/BinaryDeserializer.h>
#include <BECore/Reflection/BinarySerializer.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Reflection/XmlSerializer.h>
#include <BECore/Skeleton2D/SkeletonData.h>
#include <BECore/SkeletonTest/SkeletonTestData.h>
#include <Common/Printers.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kRootName = "skeleton";

        String SaveXml(const SkeletonData& data) {
            XmlSerializer serializer;
            if (serializer.BeginObject(kRootName)) {
                data.Serialize(serializer);
                serializer.EndObject();
            }
            return serializer.SaveToString();
        }

        Vector<uint8_t> SaveBinary(const SkeletonData& data) {
            BinarySerializer serializer;
            if (serializer.BeginObject(kRootName)) {
                data.Serialize(serializer);
                serializer.EndObject();
            }
            return serializer.GetData();
        }

        /// Use through ASSERT_NO_FATAL_FAILURE.
        void LoadXml(const String& xml, SkeletonData& out) {
            XmlDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromString(xml)) << xml.c_str();
            ASSERT_TRUE(deserializer.BeginObject(kRootName));
            out.Deserialize(deserializer);
            deserializer.EndObject();
            EXPECT_FALSE(deserializer.HasErrors());
        }

        /// Use through ASSERT_NO_FATAL_FAILURE.
        void LoadBinary(const Vector<uint8_t>& bytes, SkeletonData& out) {
            BinaryDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromBuffer(bytes));
            ASSERT_TRUE(deserializer.BeginObject(kRootName));
            out.Deserialize(deserializer);
            deserializer.EndObject();
            EXPECT_FALSE(deserializer.HasErrors());
        }

        /// Spot checks that name each kind of field the round trip must carry, so a field the writer skips shows up by name
        void ExpectArmSpots(const SkeletonData& data) {
            ASSERT_EQ(data.bones.size(), 3u);
            EXPECT_EQ(data.bones[2].parent, 1);
            EXPECT_EQ(data.bones[2].inherit, SkeletonInherit::NoScale);
            EXPECT_EQ(data.slots[1].color.g, 128);
            EXPECT_EQ(data.slots[2].blend, BlendMode::Add);
            ASSERT_EQ(data.skins.size(), 2u);
            ASSERT_EQ(data.skins[0].entries.size(), 3u);
            const SkeletonAttachment& hand = data.skins[0].entries[2].attachment;
            EXPECT_EQ(hand.kind, SkeletonAttachmentKind::Mesh);
            ASSERT_EQ(hand.influences.size(), 6u);
            EXPECT_EQ(hand.influences[2].weight, 0.25f);
            EXPECT_EQ(hand.influenceCounts, (Vector<int32_t>{1, 1, 2, 2}));
            EXPECT_EQ(data.skins[1].entries[0].attachment.sprite, "ArmGold"_intern);
            ASSERT_EQ(data.clips.size(), 2u);
            const SkeletonClip& wave = data.clips[ArmSkeleton::kWaveClip];
            ASSERT_EQ(wave.boneTimelines.size(), 2u);
            EXPECT_EQ(wave.boneTimelines[0].rotate[1].curve, SkeletonCurve::Bezier);
            EXPECT_EQ(wave.boneTimelines[0].rotate[1].cx1, 0.25f);
            ASSERT_EQ(wave.drawOrder.size(), 2u);
            EXPECT_EQ(wave.drawOrder[0].order, (Vector<int32_t>{2, 1, 0}));
            EXPECT_TRUE(wave.drawOrder[1].order.empty());
            ASSERT_EQ(wave.events.size(), 2u);
            EXPECT_EQ(wave.events[0].stringValue, "left");
            EXPECT_EQ(wave.events[0].intValue, 7);
        }

    }  // namespace

    TEST(SkeletonDataTest, XmlRoundTripKeepsEverything) {
        const SkeletonData original = MakeArmSkeleton();
        const String xml = SaveXml(original);

        SkeletonData loaded;
        ASSERT_NO_FATAL_FAILURE(LoadXml(xml, loaded));
        ExpectArmSpots(loaded);
        EXPECT_EQ(loaded.name, original.name);
        EXPECT_EQ(SaveXml(loaded), xml);
        EXPECT_EQ(SaveBinary(loaded), SaveBinary(original));
    }

    TEST(SkeletonDataTest, BinaryRoundTripKeepsEverything) {
        const SkeletonData original = MakeArmSkeleton();
        const Vector<uint8_t> bytes = SaveBinary(original);

        SkeletonData loaded;
        ASSERT_NO_FATAL_FAILURE(LoadBinary(bytes, loaded));
        ExpectArmSpots(loaded);
        EXPECT_EQ(SaveBinary(loaded), bytes);
        EXPECT_EQ(SaveXml(loaded), SaveXml(original));
    }

    TEST(SkeletonDataTest, EmptyFileGivesTheDefaults) {
        SkeletonData loaded;
        ASSERT_NO_FATAL_FAILURE(LoadXml("<root><skeleton/></root>", loaded));
        EXPECT_TRUE(loaded.bones.empty());
        EXPECT_TRUE(loaded.skins.empty());

        const SkeletonBone bone;
        EXPECT_EQ(bone.parent, -1);
        EXPECT_EQ(bone.scaleX, 1.0f);
        EXPECT_EQ(bone.scaleY, 1.0f);
        EXPECT_EQ(bone.rotation, 0.0f);
        EXPECT_EQ(bone.inherit, SkeletonInherit::Normal);

        const SkeletonSlot slot;
        EXPECT_EQ(slot.color.a, 255);
        EXPECT_EQ(slot.blend, BlendMode::Alpha);
        EXPECT_TRUE(slot.attachment.Empty());
    }

    TEST(SkeletonDataTest, ABoneReadsFromItsAttributes) {
        SkeletonData loaded;
        ASSERT_NO_FATAL_FAILURE(
            LoadXml(R"(<root><skeleton name="s"><bones><item name="root"/><item name="a" parent="0" x="3" rotation="90" scaleX="2" inherit="NoRotation"/></bones></skeleton></root>)", loaded));
        ASSERT_EQ(loaded.bones.size(), 2u);
        EXPECT_EQ(loaded.bones[1].parent, 0);
        EXPECT_EQ(loaded.bones[1].x, 3.0f);
        EXPECT_EQ(loaded.bones[1].rotation, 90.0f);
        EXPECT_EQ(loaded.bones[1].scaleX, 2.0f);
        EXPECT_EQ(loaded.bones[1].scaleY, 1.0f);
        EXPECT_EQ(loaded.bones[1].inherit, SkeletonInherit::NoRotation);
    }

    TEST(SkeletonDataTest, LookupsFindByNameOrSayNothing) {
        const SkeletonData data = MakeArmSkeleton();
        EXPECT_EQ(data.FindBone("hand"_intern), Optional<uint32_t>(ArmSkeleton::kHand));
        EXPECT_EQ(data.FindSlot("arm"_intern), Optional<uint32_t>(ArmSkeleton::kArmSlot));
        EXPECT_EQ(data.FindSkin("gold"_intern), Optional<uint32_t>(ArmSkeleton::kGoldSkin));
        EXPECT_EQ(data.FindClip("idle"_intern), Optional<uint32_t>(ArmSkeleton::kIdleClip));
        EXPECT_FALSE(data.FindBone("tail"_intern).has_value());
        EXPECT_FALSE(data.FindSlot(PoolString{}).has_value());
        EXPECT_FALSE(data.FindSkin("wave"_intern).has_value());
        EXPECT_FALSE(data.FindClip("gold"_intern).has_value());
    }

}  // namespace BECore::Tests
