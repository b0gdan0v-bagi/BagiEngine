#include <BECore/File/Path.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Skeleton2D/SkeletonLoader.h>
#include <BECore/Skeleton2D/SkeletonPose.h>
#include <BECore/Skeleton2D/SkeletonSkinning.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <gtest/gtest.h>

// The expected files of `tools/skeleton/tests` (ctest `BagiSpineImport.*` holds the importer to them) read by the engine's own loader.
// The numbers are worked out in Spine's space (+Y up, counter-clockwise), independently of the importer's reflection.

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

}  // namespace BECore::Tests
