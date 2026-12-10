#pragma once

#include <BECore/PoolString/StaticPoolString.h>
#include <BECore/Reflection/XmlSerializer.h>
#include <BECore/Skeleton2D/SkeletonData.h>
#include <BECore/Skeleton2D/SkeletonLoader.h>

namespace BECore::Tests {

    /// Index of each part of `MakeArmSkeleton()`; the numbers are what the tests of every `Skeleton*` file write down by hand
    namespace ArmSkeleton {
        inline constexpr uint32_t kShoulder = 0;  ///< root at the origin, a 10 long bone along +X
        inline constexpr uint32_t kElbow = 1;     ///< child of the shoulder at (10, 0)
        inline constexpr uint32_t kHand = 2;      ///< child of the elbow at (10, 0)
        inline constexpr uint32_t kBackSlot = 0;  ///< on the shoulder, an unweighted mesh `plate`
        inline constexpr uint32_t kArmSlot = 1;   ///< on the elbow, a region `armSprite`
        inline constexpr uint32_t kHandSlot = 2;  ///< on the hand, a mesh `handMesh` weighted between the elbow and the hand
        inline constexpr uint32_t kGoldSkin = 1;  ///< overrides `armSprite` with the sprite `ArmGold`
        inline constexpr uint32_t kWaveClip = 0;  ///< 1 second: rotate, translate, scale, shear, colour, attachment, draw order, events
        inline constexpr uint32_t kIdleClip = 1;  ///< 2 seconds: the elbow only
    }  // namespace ArmSkeleton

    /// Writes @p data as the root object of a skeleton file (`kSkeletonRootName`) into any serializer
    template <typename TSerializer>
    void WriteSkeletonRoot(TSerializer& serializer, const SkeletonData& data) {
        if (serializer.BeginObject(kSkeletonRootName)) {
            data.Serialize(serializer);
            serializer.EndObject();
        }
    }

    /// The text of a `.skeleton.xml` holding @p data
    inline String SaveSkeletonXml(const SkeletonData& data) {
        XmlSerializer serializer;
        WriteSkeletonRoot(serializer, data);
        return serializer.SaveToString();
    }

    inline SkeletonKey MakeKey(float time, float a, float b = 0.0f, SkeletonCurve curve = SkeletonCurve::Linear) {
        SkeletonKey key;
        key.time = time;
        key.v0 = a;
        key.v1 = b;
        key.curve = curve;
        return key;
    }

    inline SkeletonInfluence MakeInfluence(int32_t bone, float x, float y, float weight) {
        SkeletonInfluence influence;
        influence.bone = bone;
        influence.x = x;
        influence.y = y;
        influence.weight = weight;
        return influence;
    }

    /**
     * @brief A skeleton with every part of the format in it, every number exact in binary so the tests compare without a tolerance.
     *
     * Three bones in a chain along +X, three slots, a default skin and a `gold` skin, and two clips (`ArmSkeleton`).
     */
    inline SkeletonData MakeArmSkeleton() {
        SkeletonData data;
        data.name = "arm"_intern;

        data.bones.resize(3);
        data.bones[0].name = "shoulder"_intern;
        data.bones[0].length = 10.0f;
        data.bones[1].name = "elbow"_intern;
        data.bones[1].parent = 0;
        data.bones[1].x = 10.0f;
        data.bones[1].length = 10.0f;
        data.bones[2].name = "hand"_intern;
        data.bones[2].parent = 1;
        data.bones[2].x = 10.0f;
        data.bones[2].length = 4.0f;
        data.bones[2].inherit = SkeletonInherit::NoScale;

        data.slots.resize(3);
        data.slots[0].name = "back"_intern;
        data.slots[0].bone = 0;
        data.slots[0].attachment = "plate"_intern;
        data.slots[1].name = "arm"_intern;
        data.slots[1].bone = 1;
        data.slots[1].color = Color{255, 128, 64, 255};
        data.slots[1].attachment = "armSprite"_intern;
        data.slots[2].name = "hand"_intern;
        data.slots[2].bone = 2;
        data.slots[2].attachment = "handMesh"_intern;
        data.slots[2].blend = BlendMode::Add;

        SkeletonAttachment plate;
        plate.name = "plate"_intern;
        plate.kind = SkeletonAttachmentKind::Mesh;
        plate.sprite = "Plate"_intern;
        plate.uvs = {0.0f, 0.0f, 1.0f, 0.0f, 1.0f, 1.0f, 0.0f, 1.0f};
        plate.triangles = {0, 1, 2, 0, 2, 3};
        plate.positions = {0.0f, -2.0f, 8.0f, -2.0f, 8.0f, 2.0f, 0.0f, 2.0f};

        SkeletonAttachment armSprite;
        armSprite.name = "armSprite"_intern;
        armSprite.sprite = "Arm"_intern;
        armSprite.x = 5.0f;
        armSprite.rotation = 90.0f;
        armSprite.scaleX = 2.0f;
        armSprite.width = 10.0f;
        armSprite.height = 4.0f;

        // The first two vertices follow the elbow alone, the last two share the elbow and the hand 25 / 75
        SkeletonAttachment handMesh;
        handMesh.name = "handMesh"_intern;
        handMesh.kind = SkeletonAttachmentKind::Mesh;
        handMesh.sprite = "Hand"_intern;
        handMesh.color = Color{200, 200, 255, 128};
        handMesh.uvs = {0.0f, 0.0f, 1.0f, 0.0f, 1.0f, 1.0f, 0.0f, 1.0f};
        handMesh.triangles = {0, 1, 2, 0, 2, 3};
        handMesh.influenceCounts = {1, 1, 2, 2};
        handMesh.influences = {MakeInfluence(1, 10.0f, -2.0f, 1.0f), MakeInfluence(1, 10.0f, 2.0f, 1.0f),   MakeInfluence(1, 14.0f, 2.0f, 0.25f),
                               MakeInfluence(2, 4.0f, 2.0f, 0.75f),  MakeInfluence(1, 14.0f, -2.0f, 0.25f), MakeInfluence(2, 4.0f, -2.0f, 0.75f)};

        SkeletonAttachment armGold = armSprite;
        armGold.sprite = "ArmGold"_intern;

        data.skins.resize(2);
        data.skins[0].name = "default"_intern;
        data.skins[0].entries.resize(3);
        data.skins[0].entries[0].slot = 0;
        data.skins[0].entries[0].attachment = plate;
        data.skins[0].entries[1].slot = 1;
        data.skins[0].entries[1].attachment = armSprite;
        data.skins[0].entries[2].slot = 2;
        data.skins[0].entries[2].attachment = handMesh;
        data.skins[1].name = "gold"_intern;
        data.skins[1].entries.resize(1);
        data.skins[1].entries[0].slot = 1;
        data.skins[1].entries[0].attachment = armGold;

        SkeletonClip wave;
        wave.name = "wave"_intern;
        wave.duration = 1.0f;

        SkeletonBoneTimeline elbow;
        elbow.bone = 1;
        elbow.rotate = {MakeKey(0.0f, 0.0f), MakeKey(0.5f, 32.0f, 0.0f, SkeletonCurve::Bezier), MakeKey(1.0f, 0.0f)};
        elbow.rotate[1].cx1 = 0.25f;
        elbow.rotate[1].cy1 = 0.0f;
        elbow.rotate[1].cx2 = 0.75f;
        elbow.rotate[1].cy2 = 1.0f;
        elbow.scale = {MakeKey(0.0f, 1.0f, 1.0f), MakeKey(1.0f, 2.0f, 0.5f)};

        SkeletonBoneTimeline hand;
        hand.bone = 2;
        hand.translate = {MakeKey(0.0f, 0.0f, 0.0f, SkeletonCurve::Stepped), MakeKey(0.5f, 4.0f, 2.0f), MakeKey(1.0f, 0.0f, 0.0f)};
        hand.shear = {MakeKey(0.0f, 0.0f, 0.0f), MakeKey(1.0f, 8.0f, 4.0f)};
        wave.boneTimelines = {elbow, hand};

        SkeletonSlotTimeline arm;
        arm.slot = 1;
        arm.color = {MakeKey(0.0f, 255.0f, 255.0f), MakeKey(1.0f, 0.0f, 128.0f)};
        arm.color[0].v2 = 255.0f;
        arm.color[0].v3 = 255.0f;
        arm.color[1].v2 = 64.0f;
        arm.color[1].v3 = 0.0f;
        arm.attachment.resize(2);
        arm.attachment[0].time = 0.0f;
        arm.attachment[0].name = "armSprite"_intern;
        arm.attachment[1].time = 0.5f;
        wave.slotTimelines = {arm};

        wave.drawOrder.resize(2);
        wave.drawOrder[0].time = 0.5f;
        wave.drawOrder[0].order = {2, 1, 0};
        wave.drawOrder[1].time = 0.75f;

        wave.events.resize(2);
        wave.events[0].name = "step"_intern;
        wave.events[0].time = 0.25f;
        wave.events[0].intValue = 7;
        wave.events[0].floatValue = 1.5f;
        wave.events[0].stringValue = "left";
        wave.events[1].name = "land"_intern;
        wave.events[1].time = 1.0f;

        SkeletonClip idle;
        idle.name = "idle"_intern;
        idle.duration = 2.0f;
        SkeletonBoneTimeline breathe;
        breathe.bone = 1;
        breathe.rotate = {MakeKey(0.0f, 0.0f), MakeKey(1.0f, 8.0f), MakeKey(2.0f, 0.0f)};
        idle.boneTimelines = {breathe};

        data.clips = {wave, idle};
        return data;
    }

}  // namespace BECore::Tests
