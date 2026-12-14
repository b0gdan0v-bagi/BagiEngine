#include <BECore/Config/ContentVersion.h>
#include <Common/MigrationFixtures.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <gtest/gtest.h>

/// The step from version 7: a `ref` inside `<children>`, which the engine had not expanded
namespace BECore::Tests {

    using namespace MigrationTwin;

    namespace {

        constexpr uint32_t kFromVersion = 7;

        Path Fixtures() {
            return FixtureFolder("node_override_patches");
        }

        StepRun Apply(StringView source) {
            return RunStep(kFromVersion, source);
        }

        String Fixture(StringView file) {
            return ReadFile(Fixtures() / String(file));
        }

    }  // namespace

    TEST(MigrationStepNodePatchesTest, TheFixturesComeOutByteForByte) {
        const Vector<String> pairs = {"nested_ref", "node_file", "scene_config"};
        EXPECT_EQ(CaseNames(Fixtures()), pairs);
        EXPECT_TRUE(RefusalNames(Fixtures()).empty());
        ExpectStepFixtures(kFromVersion, Fixtures());
    }

    TEST(MigrationStepNodePatchesTest, ANodeInsideChildrenLosesItsRefAtAnyDepthWithANoteEach) {
        const StepRun run = Apply(Fixture("nested_ref.before.xml"));
        ASSERT_EQ(run.notes.size(), 5u);
        for (const Migrate::MigrationNote& note : run.notes) {
            EXPECT_EQ(note.text.find("<node ref=\"nodes/node_file\"> inside <children>"), 0u) << note.text.c_str();
        }
    }

    TEST(MigrationStepNodePatchesTest, TheChildrenOfANodeFileLoseTheirRefAndTheElementsOfAComponentKeepIt) {
        const StepRun run =
            Apply(R"(<node name="Box"><children><node ref="a" name="Inner"/></children><components><component type="X"><children><node ref="b"/></children></component></components></node>)");
        EXPECT_EQ(run.text, R"(<node name="Box"><children><node name="Inner"/></children><components><component type="X"><children><node ref="b"/></children></component></components></node>)");
        EXPECT_EQ(run.notes.size(), 1u);
        EXPECT_TRUE(run.failures.empty());
    }

    TEST(MigrationStepNodePatchesTest, AFileStampedSevenIsStampedAlsoWhenNoElementChanges) {
        for (const char* name : {"node_file", "scene_config"}) {
            SCOPED_TRACE(name);
            const Migrate::MigrationFileResult migrated = ProcessWithEngineSteps(Fixture(Format("{}.before.xml", name)));
            ASSERT_TRUE(migrated.Ok());
            EXPECT_EQ(At(migrated.applied, 0).step.fromVersion, kFromVersion);
            EXPECT_TRUE(At(migrated.applied, 0).notes.empty());
            String expected = Fixture(Format("{}.after.xml", name));
            const StringView old = "contentVersion=\"7\"";
            const size_t at = expected.find(old.data(), 0, old.size());
            ASSERT_NE(at, String::npos);
            expected.replace(at, old.size(), Format("contentVersion=\"{}\"", kContentVersion));
            const String text = Require(migrated.after);
            EXPECT_STREQ(text.c_str(), expected.c_str());
            EXPECT_FALSE(ProcessWithEngineSteps(text).after.has_value());
        }
    }

}  // namespace BECore::Tests
