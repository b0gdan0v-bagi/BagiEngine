#include <BECore/SkeletonTest/SkeletonImportExpected.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <gtest/gtest.h>

// The expected files of `tools/skeleton/tests` (ctest `BagiSpineImport.*` holds the importer to them) read by the engine's own loader.
// The numbers are worked out in Spine's space (+Y up, counter-clockwise), independently of the importer's reflection.
// The clips of `clips.json` turn and move the bone `arm`, set at Spine (3, 5) turned 30 degrees.

namespace BECore::Tests {

    namespace {

        constexpr float kTolerance = kImportTolerance;

        void ExpectDrawOrder(SkeletonPose& pose, std::initializer_list<uint32_t> expected) {
            const Span<uint32_t> order = pose.DrawOrder();
            EXPECT_EQ(Vector<uint32_t>(order.begin(), order.end()), Vector<uint32_t>(expected));
        }

    }  // namespace

    TEST(SkeletonSpineImportTest, ARegionOfATurnedBoneLandsWhereSpinePutsIt) {
        const SkeletonData data = ReadExpected("rig.skeleton.xml");

        ExpectVertices(SetupVertices(data, "arm"_intern), {{9.0f, -23.0f}, {9.0f, -27.0f}, {11.0f, -27.0f}, {11.0f, -23.0f}});
    }

    TEST(SkeletonSpineImportTest, TheDefaultSkinComesFirstSoTheOthersOverrideIt) {
        const SkeletonData data = ReadExpected("rig.skeleton.xml");
        const Optional<uint32_t> gold = data.FindSkin("gold"_intern);
        const Optional<uint32_t> arm = data.FindSlot("arm"_intern);
        const uint32_t skins[] = {Require(gold)};

        const SkeletonAttachment* plain = ResolveAttachment(data, {}, Require(arm), "arm"_intern);
        const SkeletonAttachment* golden = ResolveAttachment(data, skins, Require(arm), "arm"_intern);

        EXPECT_EQ(Require(plain).sprite, "arm"_intern);
        EXPECT_EQ(Require(golden).sprite, "gold/arm"_intern);
    }

    TEST(SkeletonSpineImportTest, AWeightedVertexFollowsEachOfItsBonesByItsShare) {
        const SkeletonData data = ReadExpected("mesh.skeleton.xml");

        // The second vertex sees two different points, (11, 2) and (20, 2): a swapped bone or weight moves it
        ExpectVertices(SetupVertices(data, "cape"_intern), {{11.0f, -2.0f}, {17.75f, -2.0f}, {3.0f, -4.0f}});
    }

    TEST(SkeletonSpineImportTest, AMeshAndTheOneLinkedToItInAnotherSkinHaveTheSameVertices) {
        const SkeletonData data = ReadExpected("mesh.skeleton.xml");
        const uint32_t red[] = {Require(data.FindSkin("red"_intern))};
        const uint32_t body = Require(data.FindSlot("body"_intern));
        const std::initializer_list<Vec2> turned = {{0.0f, -6.0f}, {0.0f, -7.0f}, {-1.0f, -6.0f}};

        ExpectVertices(SetupVertices(data, "body"_intern), turned);
        ExpectVertices(SetupVertices(data, "body"_intern, red), turned);
        EXPECT_EQ(Require(ResolveAttachment(data, red, body, "body"_intern)).sprite, "red/body"_intern);
    }

    TEST(SkeletonSpineImportTest, ATimelineTurnsAndMovesTheBoneAsSpineDoesFromItsSetup) {
        const SkeletonData data = ReadExpected("clips.skeleton.xml");
        const uint32_t arm = Require(data.FindBone("arm"_intern));

        SkeletonPose half = Sampled(data, "turn"_intern, 0.5f);
        SkeletonPose end = Sampled(data, "turn"_intern, 1.0f);

        // From 30 degrees, a linear turn of 90: -75 halfway on a screen with +Y down
        EXPECT_NEAR(half.Locals()[arm].rotation, -75.0f, kTolerance);
        EXPECT_NEAR(end.Locals()[arm].x, 13.0f, kTolerance);
        EXPECT_NEAR(end.Locals()[arm].y, -9.0f, kTolerance);
    }

    TEST(SkeletonSpineImportTest, ABezierOfSecondsAndDegreesIsWhereSpinesCurvePutsIt) {
        const SkeletonData data = ReadExpected("clips.skeleton.xml");
        const uint32_t arm = Require(data.FindBone("arm"_intern));

        // The curve from (0, 0) to (1 s, 90) with the controls (0, 0) and (0.5 s, 90) passes (0.3125 s, 45) at its middle
        SkeletonPose pose = Sampled(data, "ease"_intern, 0.3125f);

        EXPECT_NEAR(pose.Locals()[arm].rotation, -75.0f, 1e-2f);
    }

    TEST(SkeletonSpineImportTest, BeforeALateFirstKeyTheBoneKeepsItsSetup) {
        const SkeletonData data = ReadExpected("clips.skeleton.xml");
        const uint32_t arm = Require(data.FindBone("arm"_intern));

        SkeletonPose before = Sampled(data, "late"_intern, 0.25f);
        SkeletonPose after = Sampled(data, "late"_intern, 0.5f);

        EXPECT_NEAR(before.Locals()[arm].rotation, -30.0f, kTolerance);
        EXPECT_NEAR(after.Locals()[arm].rotation, -120.0f, kTolerance);
    }

    TEST(SkeletonSpineImportTest, TheDrawOrderAndTheEventsOfAnAnimationArrive) {
        const SkeletonData data = ReadExpected("clips.skeleton.xml");
        const SkeletonClip& clip = data.clips[Require(data.FindClip("late"_intern))];

        SkeletonPose moved = Sampled(data, "late"_intern, 0.75f);
        SkeletonPose back = Sampled(data, "late"_intern, 1.0f);

        // The first slot shifted by two places
        ExpectDrawOrder(moved, {1, 2, 0});
        ExpectDrawOrder(back, {0, 1, 2});
        ASSERT_EQ(clip.events.size(), 2u);
        EXPECT_EQ(clip.events[0].intValue, 1);
        EXPECT_EQ(clip.events[0].stringValue, "left");
        EXPECT_EQ(clip.events[1].intValue, 2);
        EXPECT_EQ(clip.events[1].floatValue, 0.5f);
        EXPECT_EQ(clip.events[1].stringValue, "right");
    }

    TEST(SkeletonSpineImportTest, TheColourAndTheAttachmentOfASlotChange) {
        const SkeletonData data = ReadExpected("clips.skeleton.xml");
        const uint32_t arm = Require(data.FindSlot("arm"_intern));
        const uint32_t hat = Require(data.FindSlot("hat"_intern));

        SkeletonPose half = Sampled(data, "fade"_intern, 0.5f);

        const Color color = half.SlotColors()[arm];
        EXPECT_EQ(color.r, 255);
        EXPECT_EQ(color.g, 128);
        EXPECT_EQ(color.b, 128);
        EXPECT_EQ(color.a, 128);
        EXPECT_TRUE(half.SlotAttachments()[hat].Empty());
    }

}  // namespace BECore::Tests
