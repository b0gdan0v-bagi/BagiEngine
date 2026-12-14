#include <Common/MigrationFixtures.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <gtest/gtest.h>

/// The step from version 2: the segments of a `UISegmented` and the options of a `UIDropdown` that are a `UIButton`
namespace BECore::Tests {

    using namespace MigrationTwin;
    using Migrate::XmlTextDocument;
    using Migrate::XmlTextElement;

    namespace {

        constexpr uint32_t kFromVersion = 2;

        Path Fixtures() {
            return FixtureFolder("ui_group");
        }

        StepRun Apply(StringView source) {
            return RunStep(kFromVersion, source);
        }

        String Fixture(StringView file) {
            return ReadFile(Fixtures() / String(file));
        }

        /// The values of @p attribute (empty where it is absent) of the elements of @p source whose @p key is @p value
        Vector<String> ValuesWhere(StringView source, StringView key, StringView value, StringView attribute) {
            Vector<String> values;
            auto parsed = XmlTextDocument::Parse(source);
            if (!parsed) {
                ADD_FAILURE() << parsed.error().ToString().c_str();
                return values;
            }
            for (XmlTextElement* element : (*parsed)->Root().Descendants()) {
                if (StringView(element->Get(key).value_or(String{})) == value) {
                    values.push_back(element->Get(attribute).value_or(String{}));
                }
            }
            return values;
        }

        String WithoutComment(const String& text) {
            const size_t open = text.find("<!--");
            const size_t close = text.find("-->");
            EXPECT_TRUE(open != String::npos && close != String::npos);
            if (open == String::npos || close == String::npos) {
                return text;
            }
            return Format("{}{}", StringView(text).substr(0, open), StringView(text).substr(close + 3));
        }

    }  // namespace

    TEST(MigrationStepUIGroupTest, EveryFixtureCaseIsThere) {
        const Vector<String> pairs = CaseNames(Fixtures());
        for (const char* name : {"mahjong_setup", "segmented_plain", "segmented_icon", "dropdown_options", "dropdown_disabled_option", "plain_button_beside_a_group", "already_composed"}) {
            EXPECT_TRUE(eastl::find(pairs.begin(), pairs.end(), String(name)) != pairs.end()) << name;
        }
        const Vector<String> refused = {"fail_option_has_components", "fail_segment_icon_above", "fail_segment_variant_text"};
        EXPECT_EQ(RefusalNames(Fixtures()), refused);
    }

    TEST(MigrationStepUIGroupTest, TheFixturesComeOutByteForByte) {
        ExpectStepFixtures(kFromVersion, Fixtures());
    }

    TEST(MigrationStepUIGroupTest, AButtonThatIsNoChildOfAGroupIsNotMatched) {
        const StepRun run = Apply(Fixture("plain_button_beside_a_group.before.xml"));
        const Vector<String> left = {"Close", "Inside"};
        EXPECT_EQ(ValuesWhere(run.text, "type", "UIButton", "name"), left);
        EXPECT_EQ(run.notes.size(), 3u);
    }

    TEST(MigrationStepUIGroupTest, ADropdownOptionHasAClickerWithAValueAndNoAction) {
        const StepRun run = Apply(Fixture("dropdown_options.before.xml"));
        const Vector<String> values = ValuesWhere(run.text, "type", "UIInputClicker", "value");
        EXPECT_EQ(values.size(), 5u);
        for (const String& value : values) {
            EXPECT_FALSE(value.empty());
        }
        for (const String& action : ValuesWhere(run.text, "type", "UIInputClicker", "action")) {
            EXPECT_TRUE(action.empty()) << action.c_str();
        }
    }

    TEST(MigrationStepUIGroupTest, TheSelectedColorStaysOnTheElementAndSelectedIsNotWritten) {
        const StepRun run = Apply(Fixture("segmented_plain.before.xml"));
        for (const char* segment : {"LanguageEn", "SpeedFast"}) {
            const Vector<String> colors = ValuesWhere(run.text, "name", segment, "selectedColor");
            EXPECT_EQ(At(colors, 0), "40,110,60,255") << segment;
        }
        EXPECT_EQ(run.text.find("selected="), String::npos);
    }

    TEST(MigrationStepUIGroupTest, ARefusalNamesTheElementAndItsLine) {
        struct Refusal {
            const char* name;
            Vector<const char*> parts;
        };
        const Refusal refusals[] = {
            {"fail_segment_icon_above", {"button \"Stacked\"", "iconPlacement=\"Above\"", "by hand"}},
            {"fail_option_has_components", {"button \"Mixed\"", "<components> already"}},
            {"fail_segment_variant_text", {"button \"A\"", "variant sets text"}},
        };
        for (const Refusal& refusal : refusals) {
            SCOPED_TRACE(refusal.name);
            const String before = Fixture(Format("{}.before.xml", refusal.name));
            const StepRun run = Apply(before);
            ASSERT_EQ(run.failures.size(), 1u);
            for (const char* part : refusal.parts) {
                EXPECT_NE(run.failures[0].text.find(part), String::npos) << run.failures[0].text.c_str();
            }
            EXPECT_NE(LineOf(before, run.failures[0].line).find("type=\"UIButton\""), String::npos) << run.failures[0].line;
        }
    }

    TEST(MigrationStepUIGroupTest, AFileAtVersion1GoesThroughBothStepsToTheComposedText) {
        const StepRun loose = RunStep(1, ReadFile(FixtureFolder("ui_button") / "mahjong_setup.before.xml"));
        const StepRun grouped = Apply(loose.text);
        EXPECT_TRUE(loose.failures.empty());
        EXPECT_TRUE(grouped.failures.empty());
        // The two fixtures differ in their header comment alone
        EXPECT_STREQ(WithoutComment(grouped.text).c_str(), WithoutComment(Fixture("mahjong_setup.after.xml")).c_str());
        EXPECT_TRUE(ValuesWhere(grouped.text, "type", "UIButton", "name").empty());
    }

    TEST(MigrationStepUIGroupTest, AFileStampedTwoGetsTheSecondStepAlone) {
        String source = Fixture("segmented_plain.before.xml");
        const StringView root = "<node name=\"Options\" layer=\"30\">";
        const size_t at = source.find(root.data(), 0, root.size());
        ASSERT_NE(at, String::npos);
        source.insert(at + root.size() - 1, " contentVersion=\"2\"");
        const Migrate::MigrationFileResult migrated = ProcessWithEngineSteps(source);
        ASSERT_TRUE(migrated.Ok());
        EXPECT_EQ(At(migrated.applied, 0).step.fromVersion, kFromVersion);
        EXPECT_EQ(At(migrated.applied, 0).notes.size(), 5u);
    }

}  // namespace BECore::Tests
