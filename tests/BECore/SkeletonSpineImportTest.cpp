#include <BECore/File/Path.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Skeleton2D/SkeletonLoader.h>
#include <BECore/Skeleton2D/SkeletonPose.h>
#include <BECore/Skeleton2D/SkeletonSampler.h>
#include <BECore/Skeleton2D/SkeletonSkinning.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <gtest/gtest.h>

// The expected files of `tools/skeleton/tests` (ctest `BagiSpineImport.*` holds the importer to them) read by the engine's own loader.
// The numbers are worked out in Spine's space (+Y up, counter-clockwise), independently of the importer's reflection.
// The clips of `clips.json` turn and move the bone `arm`, set at Spine (3, 5) turned 30 degrees.

namespace BECore::Tests {

    namespace {

        constexpr float kTolerance = 1e-4f;

        /// A file the reader and the validator take with nothing to report, not even an unknown key; empty (and a failure) otherwise
        SkeletonData ReadExpected(const char* file) {
            const Path path = Path(__FILE__).Parent().Parent().Parent() / "tools" / "skeleton" / "tests" / "expected" / file;
            XmlDeserializer deserializer;
            deserializer.SetDiagnostics(DiagnosticsMode::Warn);
            if (!deserializer.LoadFromFile(path)) {
                ADD_FAILURE() << path.CStr() << " does not read";
                return {};
            }
            auto skeleton = ReadSkeletonData(deserializer);
            if (!skeleton) {
                ADD_FAILURE() << path.CStr() << ": " << skeleton.error().c_str();
                return {};
            }
            deserializer.FinishLoad();
            for (const DeserializeError& warning : deserializer.GetWarnings()) {
                ADD_FAILURE() << warning.path.c_str() << ": " << warning.errorMessage.c_str();
            }
            return std::move(*skeleton);
        }

        /// The world vertices of what the setup pose shows in @p slotName with @p skins on
        Vector<Vec2> SetupVertices(const SkeletonData& data, PoolString slotName, Span<const uint32_t> skins = {}) {
            const Optional<uint32_t> slot = data.FindSlot(slotName);
            if (!slot) {
                ADD_FAILURE() << "no slot " << slotName.CStr();
                return {};
            }
            const SkeletonAttachment* attachment = ResolveAttachment(data, skins, *slot, data.slots[*slot].attachment);
            if (attachment == nullptr) {
                ADD_FAILURE() << "the slot " << slotName.CStr() << " shows nothing";
                return {};
            }
            SkeletonPose pose(data);
            pose.ComputeWorld();
            Vector<Vec2> vertices(GetAttachmentVertexCount(*attachment));
            EXPECT_TRUE(ComputeAttachmentVertices(data, pose, *slot, *attachment, {vertices.data(), vertices.size()}));
            return vertices;
        }

        void ExpectVertices(const Vector<Vec2>& actual, std::initializer_list<Vec2> expected) {
            ASSERT_EQ(actual.size(), expected.size());
            size_t index = 0;
            for (const Vec2 point : expected) {
                EXPECT_NEAR(actual[index].x, point.x, kTolerance) << "vertex " << index;
                EXPECT_NEAR(actual[index].y, point.y, kTolerance) << "vertex " << index;
                ++index;
            }
        }

        /// The setup pose with @p clipName of @p data sampled over it at @p time
        SkeletonPose Sampled(const SkeletonData& data, PoolString clipName, float time) {
            SkeletonPose pose(data);
            const Optional<uint32_t> clip = data.FindClip(clipName);
            if (!clip) {
                ADD_FAILURE() << "no clip " << clipName.CStr();
                return pose;
            }
            SampleClip(data, data.clips[*clip], time, pose, 1.0f);
            return pose;
        }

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
