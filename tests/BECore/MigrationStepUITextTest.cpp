#include <Common/MigrationFixtures.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <gtest/gtest.h>

/// The step from version 4: a `UILabel`, a `UIImage` and the header text of a `UIDropdown` become components
namespace BECore::Tests {

    using namespace MigrationTwin;
    using Migrate::XmlTextDocument;
    using Migrate::XmlTextElement;

    namespace {

        constexpr uint32_t kFromVersion = 4;

        Path Fixtures() {
            return FixtureFolder("ui_text");
        }

        StepRun Apply(StringView source) {
            return RunStep(kFromVersion, source);
        }

        String Fixture(StringView file) {
            return ReadFile(Fixtures() / String(file));
        }

        /// The names of the attributes of each element of @p source whose @p key is @p value
        Vector<Vector<String>> AttributeNamesWhere(StringView source, StringView key, StringView value) {
            Vector<Vector<String>> names;
            auto parsed = XmlTextDocument::Parse(source);
            if (!parsed) {
                ADD_FAILURE() << parsed.error().ToString().c_str();
                return names;
            }
            for (const XmlTextElement* element : (*parsed)->Root().Descendants()) {
                if (StringView(element->Get(key).value_or(String{})) == value) {
                    names.push_back(element->AttributeNames());
                }
            }
            return names;
        }

        /// The attribute of the component @p type of the element named @p element; nothing when the component does not name it
        Optional<String> ComponentAttribute(StringView source, StringView element, StringView type, StringView attribute) {
            auto parsed = XmlTextDocument::Parse(source);
            if (!parsed) {
                ADD_FAILURE() << parsed.error().ToString().c_str();
                return std::nullopt;
            }
            for (const XmlTextElement* node : (*parsed)->Root().Descendants()) {
                if (StringView(node->Get("name").value_or(String{})) != element) {
                    continue;
                }
                const XmlTextElement* holder = node->Child("components");
                for (const XmlTextElement* component : holder != nullptr ? holder->Elements() : Vector<XmlTextElement*>{}) {
                    if (StringView(component->Get("type").value_or(String{})) == type) {
                        return component->Get(attribute);
                    }
                }
            }
            ADD_FAILURE() << "no " << String(type).c_str() << " on " << String(element).c_str();
            return std::nullopt;
        }

    }  // namespace

    TEST(MigrationStepUITextTest, EveryFixtureCaseIsThere) {
        const Vector<String> pairs = CaseNames(Fixtures());
        for (const char* name : {"label_all_attributes", "label_no_attributes", "label_token_color", "picture", "dropdown_mahjong", "dropdown_placeholder", "nested", "scene_config",
                                 "already_composed", "picture_under_clicker"}) {
            EXPECT_TRUE(eastl::find(pairs.begin(), pairs.end(), String(name)) != pairs.end()) << name;
        }
        const Vector<String> refused = {"fail_dropdown_components", "fail_label_components", "fail_set_dropdown_text", "fail_set_sprite", "fail_set_text", "fail_set_tint_under_clicker"};
        EXPECT_EQ(RefusalNames(Fixtures()), refused);
    }

    TEST(MigrationStepUITextTest, TheFixturesComeOutByteForByte) {
        ExpectStepFixtures(kFromVersion, Fixtures());
    }

    TEST(MigrationStepUITextTest, NoLabelOrPictureIsLeftAndADropdownStaysOneWithANoteEach) {
        for (const String& name : CaseNames(Fixtures())) {
            SCOPED_TRACE(name.c_str());
            const String before = ReadFile(Fixtures() / Format("{}.before.xml", name));
            const StepRun run = Apply(before);
            EXPECT_TRUE(ValuesWhere(run.text, "type", "UILabel", "name").empty());
            EXPECT_TRUE(ValuesWhere(run.text, "type", "UIImage", "name").empty());
            EXPECT_EQ(ValuesWhere(run.text, "type", "UIDropdown", "name"), ValuesWhere(before, "type", "UIDropdown", "name"));
        }
        EXPECT_EQ(Apply(Fixture("scene_config.before.xml")).notes.size(), 3u);
        EXPECT_EQ(Apply(Fixture("label_token_color.before.xml")).notes.size(), 3u);
        EXPECT_TRUE(Apply(Fixture("already_composed.before.xml")).notes.empty());
    }

    TEST(MigrationStepUITextTest, TheTextAttributesMoveInOneOrderAndTheRestStays) {
        const StepRun run = Apply(Fixture("label_all_attributes.before.xml"));
        const Vector<String> component = {"type",          "text",     "font", "fontFamily",  "fontWeight",  "textColor",   "align",
                                          "verticalAlign", "overflow", "wrap", "lineSpacing", "minFontSize", "textOutline", "textShadow"};
        const Vector<String> element = {"type", "name", "x", "y", "width", "height", "color", "visible", "flex", "fontSize"};
        EXPECT_EQ(At(AttributeNamesWhere(run.text, "type", "UITextComponent"), 0), component);
        EXPECT_EQ(At(AttributeNamesWhere(run.text, "name", "Full"), 0), element);
    }

    TEST(MigrationStepUITextTest, ALabelWithoutATextAttributeStillGetsItsComponent) {
        const StepRun run = Apply(Fixture("label_no_attributes.before.xml"));
        const Vector<Vector<String>> bare = {{"type"}, {"type"}};
        EXPECT_EQ(AttributeNamesWhere(run.text, "type", "UITextComponent"), bare);
    }

    TEST(MigrationStepUITextTest, APictureUnderAClickerKeepsItsTintInEveryStateAndOneBesideItIsLeftAlone) {
        const StepRun run = Apply(Fixture("picture_under_clicker.before.xml"));
        // No tint written (the default), a literal, and a theme token through a stack
        const Pair<const char*, const char*> under[] = {{"PungTile0", "255,255,255,255"}, {"Chow0Tile0", "255,240,200,255"}, {"Chow0Tile1", "@text"}};
        for (const char* state : {"hoverTint", "pressedTint", "disabledTint"}) {
            for (const auto& [name, tint] : under) {
                EXPECT_EQ(ComponentAttribute(run.text, name, "UIImageComponent", state).value_or(String{}), tint) << name << " " << state;
            }
            EXPECT_FALSE(ComponentAttribute(run.text, "Beside", "UIImageComponent", state).has_value()) << state;
        }
        EXPECT_EQ(run.notes.size(), 4u);
    }

    TEST(MigrationStepUITextTest, ADropdownGetsTheConstructorDefaultsItDoesNotNameAndFadesWhileDisabled) {
        const StepRun run = Apply(Fixture("dropdown_placeholder.before.xml"));
        const auto header = [&run](const char* dropdown, const char* attribute) { return ComponentAttribute(run.text, dropdown, "UITextComponent", attribute); };
        EXPECT_EQ(header("Level", "verticalAlign").value_or(String{}), "Center");
        EXPECT_EQ(header("Level", "wrap").value_or(String{}), "true");
        EXPECT_EQ(header("Level", "align").value_or(String{}), "Center");
        EXPECT_EQ(header("Bare", "verticalAlign").value_or(String{}), "Center");
        EXPECT_EQ(header("Bare", "wrap").value_or(String{}), "false");
        EXPECT_FALSE(header("Bare", "text").has_value());
        EXPECT_EQ(header("Level", "fadeWhenDisabled").value_or(String{}), "true");
        EXPECT_EQ(header("Bare", "fadeWhenDisabled").value_or(String{}), "true");
        const Vector<String> kept = {"type", "name", "bind", "action", "arrowColor", "disabled", "width", "height"};
        EXPECT_EQ(At(AttributeNamesWhere(run.text, "name", "Level"), 0), kept);
    }

    TEST(MigrationStepUITextTest, APlaceholderOfTheEmptyStringStaysWritten) {
        const StepRun run = Apply("<node><element type=\"UIDropdown\" name=\"D\" text=\"\"/></node>");
        const Optional<String> text = ComponentAttribute(run.text, "D", "UITextComponent", "text");
        ASSERT_TRUE(text.has_value()) << run.text.c_str();
        EXPECT_TRUE(text->empty());
    }

    TEST(MigrationStepUITextTest, AVariantThatSetsOnlyTheLayoutDoesNotRefuse) {
        String source = Fixture("fail_set_text.before.xml");
        const StringView moved = " text=\"Short\"";
        const size_t at = source.find(moved.data(), 0, moved.size());
        ASSERT_NE(at, String::npos);
        source.erase(at, moved.size());
        const StepRun run = Apply(source);
        EXPECT_TRUE(run.failures.empty());
        EXPECT_EQ(run.notes.size(), 1u);
        EXPECT_NE(run.text.find("<set element=\"Title\" x=\"0\" width=\"90%\" fontSize=\"30\" />"), String::npos);
    }

    TEST(MigrationStepUITextTest, ARefusalNamesTheElementAndItsLine) {
        struct Refusal {
            const char* name;
            Vector<const char*> parts;
        };
        const Refusal refusals[] = {
            {"fail_label_components", {"label \"Hinted\"", "<components> already", "by hand"}},
            {"fail_dropdown_components", {"dropdown \"Level\"", "<components> already"}},
            {"fail_set_text", {"label \"Title\"", "variant sets text"}},
            {"fail_set_sprite", {"picture \"Star\"", "variant sets sprite"}},
            {"fail_set_dropdown_text", {"dropdown \"Level\"", "variant sets overflow"}},
            {"fail_set_tint_under_clicker", {"picture \"PlayIcon\"", "variant sets tint"}},
        };
        for (const Refusal& refusal : refusals) {
            SCOPED_TRACE(refusal.name);
            const String before = Fixture(Format("{}.before.xml", refusal.name));
            const StepRun run = Apply(before);
            ASSERT_EQ(run.failures.size(), 1u);
            for (const char* part : refusal.parts) {
                EXPECT_NE(run.failures[0].text.find(part), String::npos) << run.failures[0].text.c_str();
            }
            const String line = LineOf(before, run.failures[0].line);
            EXPECT_TRUE(line.find("type=\"UILabel\"") != String::npos || line.find("type=\"UIImage\"") != String::npos || line.find("type=\"UIDropdown\"") != String::npos) << line.c_str();
        }
    }

    TEST(MigrationStepUITextTest, AFileStampedFourStartsAtThisStep) {
        const Migrate::MigrationFileResult migrated = ProcessWithEngineSteps(Fixture("scene_config.before.xml"));
        ASSERT_TRUE(migrated.Ok());
        EXPECT_EQ(At(migrated.applied, 0).step.fromVersion, kFromVersion);
        EXPECT_EQ(At(migrated.applied, 0).notes.size(), 3u);
        String expected = Fixture("scene_config.after.xml");
        const StringView old = "contentVersion=\"4\"";
        const size_t at = expected.find(old.data(), 0, old.size());
        ASSERT_NE(at, String::npos);
        expected.replace(at, old.size(), Format("contentVersion=\"{}\"", 1 + Migrate::EngineMigrationSteps().size()));
        EXPECT_STREQ(Require(migrated.after).c_str(), expected.c_str());
    }

}  // namespace BECore::Tests
