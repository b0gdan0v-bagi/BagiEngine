#include <BECore/UI/UIImageComponent.h>
#include <Common/MigrationFixtures.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <gtest/gtest.h>

/// The step from version 1: a `UIButton` that is no child of a group becomes a composed element
namespace BECore::Tests {

    using namespace MigrationTwin;
    using Migrate::XmlTextDocument;
    using Migrate::XmlTextElement;

    namespace {

        constexpr uint32_t kFromVersion = 1;

        Path Fixtures() {
            return FixtureFolder("ui_button");
        }

        StepRun Apply(StringView source) {
            return RunStep(kFromVersion, source);
        }

        /// The names of the `UIButton` elements of @p source, only the children of a group when @p groupChildrenOnly
        Vector<String> Buttons(StringView source, bool groupChildrenOnly) {
            Vector<String> names;
            auto parsed = XmlTextDocument::Parse(source);
            if (!parsed) {
                ADD_FAILURE() << parsed.error().ToString().c_str();
                return names;
            }
            for (XmlTextElement* element : (*parsed)->Root().Descendants()) {
                if (element->Get("type").value_or(String{}) != "UIButton") {
                    continue;
                }
                const XmlTextElement* holder = element->Parent();
                const XmlTextElement* owner = holder != nullptr ? holder->Parent() : nullptr;
                const String group = owner != nullptr ? owner->Get("type").value_or(String{}) : String{};
                if (!groupChildrenOnly || group == "UISegmented" || group == "UIDropdown") {
                    names.push_back(element->Get("name").value_or(String{}));
                }
            }
            return names;
        }

        bool Holds(const String& text, StringView part) {
            return StringView(text).find(part) != StringView::npos;
        }

    }  // namespace

    TEST(MigrationStepUIButtonTest, EveryFixtureCaseIsThere) {
        const Vector<String> pairs = CaseNames(Fixtures());
        for (const char* name : {"mahjong_hints_button", "mahjong_hand_over_action", "mahjong_setup", "game_menu_hud", "blocker", "text_attributes", "disabled_tooltip", "with_children",
                                 "already_composed", "icon_attributes_without_icon", "long_caption", "icon_only", "icon_text"}) {
            EXPECT_TRUE(eastl::find(pairs.begin(), pairs.end(), String(name)) != pairs.end()) << name;
        }
        const Vector<String> refused = {"fail_has_components", "fail_icon_above", "fail_icon_variant_font_size", "fail_icon_with_children", "fail_interactive_off", "fail_set_text"};
        EXPECT_EQ(RefusalNames(Fixtures()), refused);
    }

    TEST(MigrationStepUIButtonTest, TheFixturesComeOutByteForByte) {
        ExpectStepFixtures(kFromVersion, Fixtures());
    }

    TEST(MigrationStepUIButtonTest, OnlyTheChildrenOfAGroupStayButtons) {
        for (const String& name : CaseNames(Fixtures())) {
            SCOPED_TRACE(name.c_str());
            const String before = ReadFile(Fixtures() / Format("{}.before.xml", name));
            EXPECT_EQ(Buttons(Apply(before).text, false), Buttons(before, true));
        }
    }

    TEST(MigrationStepUIButtonTest, ARefusalNamesTheElementAndItsLine) {
        struct Refusal {
            const char* name;
            Vector<const char*> parts;
            size_t count = 1;  // every refused button is reported
        };
        const Refusal refusals[] = {
            {"fail_icon_above", {"button \"Stacked\"", "iconPlacement=\"Above\"", "by hand"}},
            {"fail_icon_with_children", {"button \"Badged\"", "has an icon and <children>", "by hand"}, 2},
            {"fail_icon_variant_font_size", {"button \"Play\"", "variant sets fontSize"}},
            {"fail_set_text", {"button \"Go\"", "variant sets text"}},
            {"fail_interactive_off", {"button \"Dead\"", "interactive=\"false\""}},
            {"fail_has_components", {"button \"Mixed\"", "<components> already"}},
        };
        for (const Refusal& refusal : refusals) {
            SCOPED_TRACE(refusal.name);
            const String before = ReadFile(Fixtures() / Format("{}.before.xml", refusal.name));
            const StepRun run = Apply(before);
            EXPECT_EQ(run.failures.size(), refusal.count);
            for (const char* part : refusal.parts) {
                EXPECT_TRUE(Holds(At(run.failures, 0).text, part)) << At(run.failures, 0).text.c_str();
            }
            for (const Migrate::MigrationNote& failure : run.failures) {
                EXPECT_TRUE(Holds(LineOf(before, failure.line), "type=\"UIButton\"")) << failure.line;
            }
        }
    }

    TEST(MigrationStepUIButtonTest, AFileIsMigratedByTheEngineStepsAndStamped) {
        const String hints = ReadFile(Fixtures() / "mahjong_hints_button.before.xml");
        const Migrate::MigrationFileResult migrated = ProcessWithEngineSteps(hints);
        ASSERT_TRUE(migrated.Ok());
        EXPECT_EQ(At(migrated.applied, 0).step.name, "ui-button-to-components");
        EXPECT_EQ(At(migrated.applied, 0).notes.size(), 1u);

        String text = Require(migrated.after);
        const String stamp = Format(" contentVersion=\"{}\"", 1 + Migrate::EngineMigrationSteps().size());
        const size_t at = text.find(stamp);
        ASSERT_NE(at, String::npos) << text.c_str();
        text.erase(at, stamp.size());
        EXPECT_STREQ(text.c_str(), ReadFile(Fixtures() / "mahjong_hints_button.after.xml").c_str());

        const Migrate::MigrationFileResult menu = ProcessWithEngineSteps(ReadFile(Fixtures() / "game_menu_hud.before.xml"));
        EXPECT_EQ(At(menu.applied, 0).notes.size(), 4u);
    }

    TEST(MigrationStepUIButtonTest, LineEndingsAndAMissingFinalNewlineStay) {
        const StepRun run = Apply("<node name=\"N\">\r\n  <components>\r\n    <element type=\"UIButton\" name=\"B\" text=\"Go\" action=\"A\"/>\r\n  </components>\r\n</node>");
        EXPECT_TRUE(run.failures.empty());
        EXPECT_STREQ(run.text.c_str(), "<node name=\"N\">\r\n  <components>\r\n    <element type=\"UIElement\" name=\"B\">\r\n      <components>\r\n"
                                       "        <component type=\"UITextComponent\" text=\"Go\" align=\"Center\" verticalAlign=\"Center\" wrap=\"false\"/>\r\n"
                                       "        <component type=\"UIInputClicker\" action=\"A\"/>\r\n      </components>\r\n    </element>\r\n  </components>\r\n</node>");
    }

    TEST(MigrationStepUIButtonTest, EveryFieldOfTheOldButtonLeavesForItsComponentInOneOrder) {
        const StepRun run = Apply("<node>\n"
                                  "  <element type=\"UIButton\" name=\"B\" interactive=\"true\" tooltip=\"tip\" disabled=\"true\" value=\"v\" action=\"a\" textShadow=\"s\" textOutline=\"o\""
                                  " minFontSize=\"8\" lineSpacing=\"2\" wrap=\"true\" overflow=\"Clip\" verticalAlign=\"Top\" align=\"Left\" textColor=\"1,2,3,4\" fontWeight=\"700\""
                                  " fontFamily=\"m\" font=\"f\" text=\"t\" fontSize=\"20\" iconPlacement=\"Left\" iconSize=\"4\" iconTint=\"5,6,7,8\"/>\n"
                                  "</node>\n");
        EXPECT_TRUE(run.failures.empty());
        EXPECT_STREQ(run.text.c_str(), "<node>\n"
                                       "  <element type=\"UIElement\" name=\"B\" fontSize=\"20\">\n"
                                       "    <components>\n"
                                       "      <component type=\"UITextComponent\" text=\"t\" font=\"f\" fontFamily=\"m\" fontWeight=\"700\" textColor=\"1,2,3,4\" align=\"Left\""
                                       " verticalAlign=\"Top\" overflow=\"Clip\" wrap=\"true\" lineSpacing=\"2\" minFontSize=\"8\" textOutline=\"o\" textShadow=\"s\"/>\n"
                                       "      <component type=\"UIInputClicker\" action=\"a\" value=\"v\" disabled=\"true\"/>\n"
                                       "      <component type=\"UITooltipComponent\" text=\"tip\"/>\n"
                                       "    </components>\n"
                                       "  </element>\n"
                                       "</node>\n");
    }

    TEST(MigrationStepUIButtonTest, AnUnnamedButtonIsComposed) {
        const StepRun run = Apply("<node><element type=\"UIButton\" width=\"48\" height=\"48\"/></node>");
        EXPECT_TRUE(run.failures.empty());
        EXPECT_FALSE(Holds(run.text, "name="));
        EXPECT_TRUE(Holds(run.text, "type=\"UIInputClicker\"")) << run.text.c_str();
    }

    TEST(MigrationStepUIButtonTest, AnEmptyTextIsNoCaptionAndAnUnnamedIconButtonHasUnnamedChildren) {
        const StepRun run = Apply("<node><element type=\"UIButton\" icon=\"i\" text=\"\"/></node>");
        EXPECT_TRUE(run.failures.empty());
        EXPECT_FALSE(Holds(run.text, "UITextComponent"));
        EXPECT_FALSE(Holds(run.text, "Caption"));
        EXPECT_FALSE(Holds(run.text, "name="));
    }

    TEST(MigrationStepUIButtonTest, TheChildrenAreNamedByTheNameAsTheFileWritesIt) {
        const StepRun run = Apply("<node><element type=\"UIButton\" name=\"A&amp;B\" icon=\"i\" text=\"x\"/></node>");
        EXPECT_TRUE(Holds(run.text, "name=\"A&amp;BIcon\"")) << run.text.c_str();
        EXPECT_TRUE(Holds(run.text, "name=\"A&amp;BCaption\"")) << run.text.c_str();
    }

    TEST(MigrationStepUIButtonTest, AWrappedValueReadsTheSameInTheComponent) {
        for (const char* lineBreak : {"\n", "\r\n"}) {
            const StepRun run = Apply(Format("<node>{0}  <components>{0}    <element type=\"UIButton\" name=\"B\" text=\"First{0}second\tthird&#10;fourth\""
                                             " tooltip=\"one{0}two\" action=\"A\"/>{0}  </components>{0}</node>{0}",
                                             lineBreak));
            ASSERT_TRUE(run.failures.empty());
            auto parsed = XmlTextDocument::Parse(run.text);
            ASSERT_TRUE(parsed.has_value()) << run.text.c_str();
            Vector<String> texts;
            for (XmlTextElement* element : (*parsed)->Root().Descendants()) {
                if (element->Has("text")) {
                    texts.push_back(Require(element->Get("text")));
                }
            }
            ASSERT_EQ(texts.size(), 2u) << run.text.c_str();
            EXPECT_STREQ(texts[0].c_str(), "First second third\nfourth");
            EXPECT_STREQ(texts[1].c_str(), "one two");
        }
    }

    TEST(MigrationStepUIButtonTest, AVariantMayKeepSettingTheLayoutAndAnotherCanvasIsNotLookedAt) {
        const StepRun run = Apply("<node><components>"
                                  "<component type=\"UICanvasComponent\"><elements><element type=\"UIButton\" name=\"Go\" text=\"Go\"/></elements>"
                                  "<variants><variant><overrides><set element=\"Go\" x=\"1\" width=\"50%\" fontSize=\"30\" visible=\"false\"/></overrides></variant></variants></component>"
                                  "<component type=\"UICanvasComponent\"><variants><variant><overrides><set element=\"Go\" text=\"Other canvas\"/></overrides></variant></variants></component>"
                                  "</components></node>");
        EXPECT_TRUE(run.failures.empty());
        EXPECT_EQ(run.notes.size(), 1u);
    }

    TEST(MigrationStepUIButtonTest, AVariantOfAMovedAttributeOfAnIconButtonIsRefusedAndOfItsFontSizeOnlyWithACaption) {
        const auto source = [](StringView attributes, StringView button) {
            return Format("<node><components><component type=\"UICanvasComponent\"><elements><element type=\"UIButton\" name=\"Go\" {}/></elements>"
                          "<variants><variant><overrides><set element=\"Go\" {}/></overrides></variant></variants></component></components></node>",
                          button, attributes);
        };
        const StepRun layout = Apply(source("x=\"1\" width=\"50%\" visible=\"false\" anchor=\"Center\"", "icon=\"i\" text=\"Go\""));
        EXPECT_TRUE(layout.failures.empty());
        EXPECT_EQ(layout.notes.size(), 1u);
        EXPECT_TRUE(Apply(source("fontSize=\"30\"", "icon=\"i\"")).failures.empty());
        for (const char* attributes : {"fontSize=\"30\"", "text=\"Go!\"", "icon=\"j\"", "iconTint=\"1,2,3,4\"", "disabled=\"true\""}) {
            EXPECT_EQ(Apply(source(attributes, "icon=\"i\" text=\"Go\"")).failures.size(), 1u) << attributes;
        }
    }

    TEST(MigrationStepUIButtonTest, APlacementAboveIsRefusedOnlyWithACaption) {
        EXPECT_TRUE(Apply("<node><element type=\"UIButton\" name=\"B\" icon=\"i\" iconPlacement=\"Above\"/></node>").failures.empty());
        EXPECT_EQ(Apply("<node><element type=\"UIButton\" name=\"B\" icon=\"i\" iconPlacement=\"Above\" text=\"x\"/></node>").failures.size(), 1u);
    }

    TEST(MigrationStepUIButtonTest, EachLayoutAttributeOfAnIconButtonIsRefused) {
        for (const char* attribute : {"layout", "direction", "spacing", "padding", "crossAlign", "wrapChildren"}) {
            const StepRun run = Apply(Format("<node><element type=\"UIButton\" name=\"B\" icon=\"i\" {}=\"x\"/></node>", attribute));
            ASSERT_EQ(run.failures.size(), 1u) << attribute;
            EXPECT_TRUE(Holds(run.failures[0].text, attribute)) << attribute;
        }
        EXPECT_TRUE(Apply("<node><element type=\"UIButton\" name=\"B\" text=\"x\" spacing=\"4\" padding=\"2\"/></node>").failures.empty());
    }

    TEST(MigrationStepUIButtonTest, AButtonTooDeepForItsChildrenIsRefused) {
        // The icon child needs four levels under the button, a plain button two
        String open;
        String close;
        for (size_t depth = 1; depth + 2 < ReaderLimits::kMaxXmlNesting; ++depth) {
            open += "<a>";
            close += "</a>";
        }
        EXPECT_TRUE(Apply(Format("{}<element type=\"UIButton\" name=\"B\"/>{}", open, close)).failures.empty());
        const StepRun icon = Apply(Format("{}<element type=\"UIButton\" name=\"B\" icon=\"i\"/>{}", open, close));
        ASSERT_EQ(icon.failures.size(), 1u);
        EXPECT_TRUE(Holds(icon.failures[0].text, "button \"B\" cannot be composed")) << icon.failures[0].text.c_str();
    }

    TEST(MigrationStepUIButtonTest, AnIconIsLaidOutByTheNumbersOfTheImageComponent) {
        const auto percent = [](float share) { return static_cast<int>(share * 100.0f + 0.5f); };
        const StepRun only = Apply("<node><element type=\"UIButton\" name=\"B\" icon=\"i\"/></node>");
        EXPECT_TRUE(Holds(only.text, Format("width=\"{}%\"", percent(UIImageComponent::kIconOnlyShare)))) << only.text.c_str();
        const StepRun captioned = Apply("<node><element type=\"UIButton\" name=\"B\" icon=\"i\" text=\"x\"/></node>");
        EXPECT_TRUE(Holds(captioned.text, Format("height=\"{}%\"", percent(UIImageComponent::kIconWithTextShare)))) << captioned.text.c_str();
        EXPECT_TRUE(Holds(captioned.text, Format("padding=\"{},0,0,0\"", static_cast<int>(UIImageComponent::kIconPadding)))) << captioned.text.c_str();
        EXPECT_TRUE(Holds(captioned.text, Format("spacing=\"{}\"", static_cast<int>(UIImageComponent::kIconGap)))) << captioned.text.c_str();
    }

}  // namespace BECore::Tests
