#include <BECore/Config/ContentVersion.h>
#include <Common/MigrationFixtures.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <gtest/gtest.h>

/// The step from version 5: `enabled` on a scene component, which the engine had ignored
namespace BECore::Tests {

    using namespace MigrationTwin;

    namespace {

        constexpr uint32_t kFromVersion = 5;

        Path Fixtures() {
            return FixtureFolder("component_enabled");
        }

        StepRun Apply(StringView source) {
            return RunStep(kFromVersion, source);
        }

        String Fixture(StringView file) {
            return ReadFile(Fixtures() / String(file));
        }

        String NodeWith(StringView component) {
            return Format("<node name=\"N\"><components>{}</components></node>", component);
        }

    }  // namespace

    TEST(MigrationStepEnabledTest, TheFixturesComeOutByteForByte) {
        const Vector<String> pairs = {"node_file", "scene_config"};
        EXPECT_EQ(CaseNames(Fixtures()), pairs);
        const Vector<String> refused = {"fail_game_class"};
        EXPECT_EQ(RefusalNames(Fixtures()), refused);
        ExpectStepFixtures(kFromVersion, Fixtures());
    }

    TEST(MigrationStepEnabledTest, OneNotePerComponentWithItsTypeAndTheValueThatWasWritten) {
        const StepRun run = Apply(Fixture("scene_config.before.xml"));
        const Vector<String> types = {"TransformComponent", "QuadRendererComponent", "TextComponent", "QuadRendererComponent", "UICanvasComponent"};
        Vector<String> noted;
        for (const Migrate::MigrationNote& note : run.notes) {
            noted.push_back(String(StringView(note.text).substr(0, note.text.find(':'))));
        }
        EXPECT_EQ(noted, types);
        EXPECT_NE(At(run.notes, 2).text.find("enabled=\"False\""), String::npos) << At(run.notes, 2).text.c_str();
    }

    TEST(MigrationStepEnabledTest, AValueTheLoaderReadsAsTrueStaysOnAClassOfAGameToo) {
        for (const char* value : {"true", "1"}) {
            const String text = NodeWith(Format("<component type=\"DoorComponent\" enabled=\"{}\"/>", value));
            const StepRun run = Apply(text);
            EXPECT_STREQ(run.text.c_str(), text.c_str());
            EXPECT_TRUE(run.notes.empty());
            EXPECT_TRUE(run.failures.empty());
        }
    }

    TEST(MigrationStepEnabledTest, OnlyAComponentInTheComponentsOfANodeIsMatched) {
        for (const char* text : {
                 R"(<element type="UIElement"><components><component type="UITextComponent" enabled="false"/></components></element>)",
                 R"(<node name="N"><component type="QuadRendererComponent" enabled="false"/></node>)",
                 R"(<node name="N"><data><components><component type="QuadRendererComponent" enabled="false"/></components></data></node>)",
             }) {
            const StepRun run = Apply(text);
            EXPECT_STREQ(run.text.c_str(), text);
            EXPECT_TRUE(run.notes.empty());
            EXPECT_TRUE(run.failures.empty());
        }
    }

    TEST(MigrationStepEnabledTest, AClassOfAGameIsRefusedInlineAndInAnOverride) {
        const String inlined = NodeWith(R"(<component type="DoorComponent" enabled="0"/>)");
        const String overridden =
            R"(<SceneManager><scenes><scene><nodes><node ref="nodes/Door"><components><component type="DoorComponent" enabled="false"/></components></node></nodes></scene></scenes></SceneManager>)";
        for (const String& text : {inlined, overridden}) {
            const StepRun run = Apply(text);
            EXPECT_TRUE(run.notes.empty());
            ASSERT_EQ(run.failures.size(), 1u);
            EXPECT_NE(run.failures[0].text.find("\"DoorComponent\""), String::npos) << run.failures[0].text.c_str();
            EXPECT_NE(run.failures[0].text.find("rename the field"), String::npos) << run.failures[0].text.c_str();
        }
    }

    TEST(MigrationStepEnabledTest, ARefusedFileGetsNoNewTextAndTheRefusalNamesTheLine) {
        const Migrate::MigrationFileResult refused = ProcessWithEngineSteps(Fixture("fail_game_class.before.xml"));
        EXPECT_FALSE(refused.after.has_value());
        ASSERT_EQ(refused.failures.size(), 1u);
        EXPECT_EQ(refused.failures[0].step.name, "scene-component-enabled");
        EXPECT_EQ(refused.failures[0].note.line, 5u);
    }

    TEST(MigrationStepEnabledTest, AFileStampedFiveStartsAtThisStepAndASecondRunFindsNothing) {
        const Migrate::MigrationFileResult migrated = ProcessWithEngineSteps(Fixture("scene_config.before.xml"));
        ASSERT_TRUE(migrated.Ok());
        EXPECT_EQ(At(migrated.applied, 0).step.fromVersion, kFromVersion);
        EXPECT_EQ(At(migrated.applied, 0).notes.size(), 5u);
        String expected = Fixture("scene_config.after.xml");
        const StringView old = "contentVersion=\"5\"";
        const size_t at = expected.find(old.data(), 0, old.size());
        ASSERT_NE(at, String::npos);
        expected.replace(at, old.size(), Format("contentVersion=\"{}\"", kContentVersion));
        const String text = Require(migrated.after);
        EXPECT_STREQ(text.c_str(), expected.c_str());
        EXPECT_FALSE(ProcessWithEngineSteps(text).after.has_value());
    }

}  // namespace BECore::Tests
