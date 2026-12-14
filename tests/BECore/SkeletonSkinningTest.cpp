#include <BECore/Skeleton2D/SkeletonSkinning.h>
#include <BECore/SkeletonTest/SkeletonTestData.h>
#include <Common/AllocCheck.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr float kTolerance = 1e-5f;

        void ExpectVec(Vec2 actual, float x, float y) {
            EXPECT_NEAR(actual.x, x, kTolerance);
            EXPECT_NEAR(actual.y, y, kTolerance);
        }

        const SkeletonAttachment& AttachmentOf(const SkeletonData& data, uint32_t slot) {
            return data.skins[0].entries[slot].attachment;
        }

        /// The arm with a second override of `armSprite`, so the order of the skins can be told apart
        SkeletonData MakeArmWithRedSkin() {
            SkeletonData data = MakeArmSkeleton();
            SkeletonSkin red;
            red.name = "red"_intern;
            red.entries.resize(1);
            red.entries[0].slot = ArmSkeleton::kArmSlot;
            red.entries[0].attachment = data.skins[ArmSkeleton::kGoldSkin].entries[0].attachment;
            red.entries[0].attachment.sprite = "ArmRed"_intern;
            data.skins.push_back(red);
            return data;
        }

        constexpr uint32_t kRedSkin = 2;

    }  // namespace

    TEST(SkeletonSkinningTest, TheDefaultSkinIsTheFallbackWhateverIsActive) {
        const SkeletonData data = MakeArmWithRedSkin();
        const Span<const uint32_t> none;

        const SkeletonAttachment* plain = ResolveAttachment(data, none, ArmSkeleton::kArmSlot, "armSprite"_intern);
        ASSERT_NE(plain, nullptr);
        EXPECT_EQ(plain->sprite, "Arm"_intern);

        // Gold has an entry for the arm only: the plate comes from the default skin
        const uint32_t gold[] = {ArmSkeleton::kGoldSkin};
        const SkeletonAttachment* fallback = ResolveAttachment(data, gold, ArmSkeleton::kBackSlot, "plate"_intern);
        ASSERT_NE(fallback, nullptr);
        EXPECT_EQ(fallback, &AttachmentOf(data, ArmSkeleton::kBackSlot));
    }

    TEST(SkeletonSkinningTest, TheLastActiveSkinThatHasTheEntryWins) {
        const SkeletonData data = MakeArmWithRedSkin();

        const uint32_t goldThenRed[] = {ArmSkeleton::kGoldSkin, kRedSkin};
        EXPECT_EQ(ResolveAttachment(data, goldThenRed, ArmSkeleton::kArmSlot, "armSprite"_intern)->sprite, "ArmRed"_intern);

        const uint32_t redThenGold[] = {kRedSkin, ArmSkeleton::kGoldSkin};
        EXPECT_EQ(ResolveAttachment(data, redThenGold, ArmSkeleton::kArmSlot, "armSprite"_intern)->sprite, "ArmGold"_intern);

        // A later skin with nothing for the slot does not hide an earlier one
        const uint32_t goldThenDefault[] = {ArmSkeleton::kGoldSkin, 0};
        EXPECT_EQ(ResolveAttachment(data, goldThenDefault, ArmSkeleton::kArmSlot, "armSprite"_intern)->sprite, "ArmGold"_intern);
    }

    TEST(SkeletonSkinningTest, AnEntryIsFoundBySlotAndName) {
        const SkeletonData data = MakeArmSkeleton();
        const Span<const uint32_t> none;

        EXPECT_EQ(ResolveAttachment(data, none, ArmSkeleton::kBackSlot, "armSprite"_intern), nullptr);
        EXPECT_EQ(ResolveAttachment(data, none, ArmSkeleton::kArmSlot, "nothing"_intern), nullptr);
        EXPECT_EQ(ResolveAttachment(data, none, ArmSkeleton::kArmSlot, PoolString{}), nullptr);
        EXPECT_EQ(ResolveAttachment(data, none, 99, "armSprite"_intern), nullptr);
    }

    TEST(SkeletonSkinningTest, ASkinIndexOutOfRangeIsSkipped) {
        const SkeletonData data = MakeArmSkeleton();
        const uint32_t skins[] = {77};
        const SkeletonAttachment* found = ResolveAttachment(data, skins, ArmSkeleton::kArmSlot, "armSprite"_intern);
        ASSERT_NE(found, nullptr);
        EXPECT_EQ(found->sprite, "Arm"_intern);
    }

    TEST(SkeletonSkinningTest, VertexCountsAreFourForARegionAndTheUvsForAMesh) {
        const SkeletonData data = MakeArmSkeleton();
        EXPECT_EQ(GetAttachmentVertexCount(AttachmentOf(data, ArmSkeleton::kArmSlot)), 4u);
        EXPECT_EQ(GetAttachmentVertexCount(AttachmentOf(data, ArmSkeleton::kBackSlot)), 4u);

        SkeletonAttachment triangle;
        triangle.kind = SkeletonAttachmentKind::Mesh;
        triangle.uvs = {0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f};
        EXPECT_EQ(GetAttachmentVertexCount(triangle), 3u);
    }

    TEST(SkeletonSkinningTest, RegionCornersAreTopLeftTopRightBottomRightBottomLeft) {
        const SkeletonData data = MakeArmSkeleton();
        SkeletonPose pose(data);
        Array<Vec2, 4> corners;

        ASSERT_TRUE(ComputeAttachmentVertices(data, pose, ArmSkeleton::kArmSlot, AttachmentOf(data, ArmSkeleton::kArmSlot), {corners.data(), corners.size()}));

        // The box is 10 by 4, scaled 2 along x, turned 90 degrees about its centre (5, 0) of the elbow, which is at (10, 0)
        ExpectVec(corners[0], 17.0f, -10.0f);
        ExpectVec(corners[1], 17.0f, 10.0f);
        ExpectVec(corners[2], 13.0f, 10.0f);
        ExpectVec(corners[3], 13.0f, -10.0f);
    }

    TEST(SkeletonSkinningTest, ARegionOnATurnedBoneFollowsTheBonesWorldMap) {
        const SkeletonData data = MakeArmSkeleton();
        SkeletonPose pose(data);
        pose.Locals()[ArmSkeleton::kElbow].rotation = 90.0f;
        pose.ComputeWorld();
        Array<Vec2, 4> corners;

        ASSERT_TRUE(ComputeAttachmentVertices(data, pose, ArmSkeleton::kArmSlot, AttachmentOf(data, ArmSkeleton::kArmSlot), {corners.data(), corners.size()}));

        // The elbow's axes are now (0, 1) and (-1, 0): a point (x, y) of the bone is at (10 - y, x)
        ExpectVec(corners[0], 20.0f, 7.0f);
        ExpectVec(corners[1], 0.0f, 7.0f);
        ExpectVec(corners[2], 0.0f, 3.0f);
        ExpectVec(corners[3], 20.0f, 3.0f);
    }

    TEST(SkeletonSkinningTest, RegionUvsAreTheUnitSquareInTheSameOrder) {
        EXPECT_EQ(kRegionUvs[0], (Vec2{0.0f, 0.0f}));
        EXPECT_EQ(kRegionUvs[1], (Vec2{1.0f, 0.0f}));
        EXPECT_EQ(kRegionUvs[2], (Vec2{1.0f, 1.0f}));
        EXPECT_EQ(kRegionUvs[3], (Vec2{0.0f, 1.0f}));
    }

    TEST(SkeletonSkinningTest, AnUnweightedMeshIsItsPositionsThroughTheSlotBone) {
        const SkeletonData data = MakeArmSkeleton();
        SkeletonPose pose(data);
        pose.Locals()[ArmSkeleton::kShoulder].rotation = 90.0f;
        pose.ComputeWorld();
        Array<Vec2, 4> vertices;

        ASSERT_TRUE(ComputeAttachmentVertices(data, pose, ArmSkeleton::kBackSlot, AttachmentOf(data, ArmSkeleton::kBackSlot), {vertices.data(), vertices.size()}));

        // A point (x, y) of the turned shoulder is at (-y, x)
        ExpectVec(vertices[0], 2.0f, 0.0f);
        ExpectVec(vertices[1], 2.0f, 8.0f);
        ExpectVec(vertices[2], -2.0f, 8.0f);
        ExpectVec(vertices[3], -2.0f, 0.0f);
    }

    TEST(SkeletonSkinningTest, AWeightedVertexIsTheSumOfItsInfluencesAtTheirWeights) {
        const SkeletonData data = MakeArmSkeleton();
        SkeletonPose pose(data);
        // The elbow turned a quarter: it is at (10, 0) with axes (0, 1) and (-1, 0), so the hand sits at (10, 10), its axes (0, 1) and (-1, 0)
        // (it takes no scale of its parent) and, turned a quarter itself, (-1, 0) and (0, -1)
        pose.Locals()[ArmSkeleton::kElbow].rotation = 90.0f;
        pose.Locals()[ArmSkeleton::kHand].rotation = 90.0f;
        pose.ComputeWorld();
        Array<Vec2, 4> vertices;

        ASSERT_TRUE(ComputeAttachmentVertices(data, pose, ArmSkeleton::kHandSlot, AttachmentOf(data, ArmSkeleton::kHandSlot), {vertices.data(), vertices.size()}));

        // Vertices 0 and 1 follow the elbow alone: (10, -2) and (10, 2) of it
        ExpectVec(vertices[0], 12.0f, 10.0f);
        ExpectVec(vertices[1], 8.0f, 10.0f);
        // Vertex 2: 0.25 of (14, 2) of the elbow, which is (8, 14), and 0.75 of (4, 2) of the hand, which is (6, 8)
        ExpectVec(vertices[2], 6.5f, 9.5f);
        // Vertex 3: 0.25 of (14, -2) of the elbow, (12, 14), and 0.75 of (4, -2) of the hand, (6, 12)
        ExpectVec(vertices[3], 7.5f, 12.5f);
    }

    TEST(SkeletonSkinningTest, AnOutputThatIsTooSmallWritesNothing) {
        const SkeletonData data = MakeArmSkeleton();
        const SkeletonPose pose(data);
        Array<Vec2, 4> vertices;
        vertices.fill(Vec2{-1.0f, -1.0f});

        EXPECT_FALSE(ComputeAttachmentVertices(data, pose, ArmSkeleton::kArmSlot, AttachmentOf(data, ArmSkeleton::kArmSlot), {vertices.data(), 3}));
        for (const Vec2& vertex : vertices) {
            EXPECT_EQ(vertex, (Vec2{-1.0f, -1.0f}));
        }
        EXPECT_FALSE(ComputeAttachmentVertices(data, pose, ArmSkeleton::kHandSlot, AttachmentOf(data, ArmSkeleton::kHandSlot), {}));
    }

    TEST(SkeletonSkinningTest, ResolvingAndComputingAllocateNothing) {
        const SkeletonData data = MakeArmSkeleton();
        const SkeletonPose pose(data);
        Array<Vec2, 4> vertices;
        const uint32_t skins[] = {ArmSkeleton::kGoldSkin};
        ExpectNoAllocations([&] {
            for (uint32_t slot = 0; slot < 3; ++slot) {
                const SkeletonAttachment* attachment = ResolveAttachment(data, skins, slot, data.slots[slot].attachment);
                ASSERT_NE(attachment, nullptr);
                EXPECT_TRUE(ComputeAttachmentVertices(data, pose, slot, *attachment, {vertices.data(), vertices.size()}));
            }
        });
    }

}  // namespace BECore::Tests
