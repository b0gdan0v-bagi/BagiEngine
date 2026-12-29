#include <BECore/Config/StringXmlWriter.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/UIInput.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Reflection/XmlSerializer.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Text/FontAtlasLibrary.h>
#include <BECore/Time/Time.h>
#include <BECore/UI/UIBadgeComponent.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/UI/UIChartComponent.h>
#include <BECore/UI/UICounterComponent.h>
#include <BECore/UI/UICssParser.h>
#include <BECore/UI/UIDocument.h>
#include <BECore/UI/UIEnvironment.h>
#include <BECore/UI/UIHtmlParser.h>
#include <BECore/UI/UIImageComponent.h>
#include <BECore/UI/UIInputClicker.h>
#include <BECore/UI/UIListView.h>
#include <BECore/UI/UIPages.h>
#include <BECore/UI/UIPanel.h>
#include <BECore/UI/UIProgressBar.h>
#include <BECore/UI/UIScreenContent.h>
#include <BECore/UI/UIScrollView.h>
#include <BECore/UI/UISegmented.h>
#include <BECore/UI/UISliderComponent.h>
#include <BECore/UI/UIStrings.h>
#include <BECore/UI/UISwitchComponent.h>
#include <BECore/UI/UITable.h>
#include <BECore/UI/UITextComponent.h>
#include <BECore/UI/UITextFieldComponent.h>
#include <BECore/UI/UIThemes.h>
#include <BECore/UI/UIToggleComponent.h>
#include <BECore/UI/UITooltipComponent.h>
#include <BECore/UI/UITransitionComponent.h>
#include <BECore/UI/UITreeView.h>
#include <BECore/UI/UIVars.h>
#include <BECore/UI/UIWebCompiler.h>
#include <BECore/UI/UIWebText.h>
#include <BECore/UI/UIWindowLayer.h>
#include <BECore/UIScreenFixtures.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <Common/ScopedContentMount.h>
#include <Common/TempPath.h>
#include <Common/UIInputEvents.h>
#include <Common/UILayoutMatrix.h>
#include <Common/UITestSupport.h>
#include <Common/UITreeCompare.h>
#include <chrono>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr float kTolerance = 0.01f;

        /// The number of issues of @p report whose message contains @p text
        size_t CountIssuesMentioning(const UIWebReport& report, const char* text) {
            size_t count = 0;
            for (const UIWebIssue& issue : report.issues) {
                if (issue.message.find(text) != String::npos) {
                    ++count;
                }
            }
            return count;
        }

        /// What a compile gives: the XML, the report, the XML read back into the reflected content, and a handle on the XML nodes by element name
        struct Compiled {
            String xml;
            UIWebReport report;
            UIScreenContent content;
            pugi::xml_document document;
            bool deserializeErrors = false;

            [[nodiscard]] pugi::xml_node Find(const char* name) const {
                return FindIn(document.document_element(), name);
            }

            /// An attribute of the element of that name; "" when there is none
            [[nodiscard]] String Attr(const char* name, const char* attribute) const {
                return Find(name).attribute(attribute).as_string();
            }

            /// The component of that type of the element of that name (`UITextComponent`...); empty when there is none
            [[nodiscard]] pugi::xml_node Component(const char* name, const char* type) const {
                for (pugi::xml_node component : Find(name).child("components").children()) {
                    if (String(component.attribute("type").as_string()) == type) {
                        return component;
                    }
                }
                return {};
            }

            /// An attribute of a component of the element of that name; "" when there is none
            [[nodiscard]] String ComponentAttr(const char* name, const char* type, const char* attribute) const {
                return Component(name, type).attribute(attribute).as_string();
            }

            /// Whether a component of that type of the element of that name says that attribute
            [[nodiscard]] bool HasComponentAttr(const char* name, const char* type, const char* attribute) const {
                return !Component(name, type).attribute(attribute).empty();
            }

            [[nodiscard]] bool Has(const char* name, const char* attribute) const {
                return !Find(name).attribute(attribute).empty();
            }

            [[nodiscard]] size_t IssuesMentioning(const char* text) const {
                return CountIssuesMentioning(report, text);
            }

            [[nodiscard]] UIElement* Element(const char* name) const {
                for (const auto& element : content.elements) {
                    if (auto* found = element->FindByName(PoolString::Intern(name))) {
                        return found;
                    }
                }
                return nullptr;
            }

        private:
            static pugi::xml_node FindIn(pugi::xml_node node, const char* name) {
                for (pugi::xml_node child : node.children()) {
                    if (String(child.name()) == "element" && String(child.attribute("name").as_string()) == name) {
                        return child;
                    }
                    if (pugi::xml_node found = FindIn(child, name)) {
                        return found;
                    }
                }
                return {};
            }
        };

        UniquePtr<Compiled> Compile(const String& html, const String& css = {}) {
            auto compiled = MakeUnique<Compiled>();
            const String source = css.empty() ? html : Format("<style>{}</style>{}", css, html);
            compiled->xml = UIWebCompiler::Compile(source, {}, compiled->report);
            EXPECT_TRUE(compiled->document.load_string(compiled->xml.c_str())) << compiled->xml.c_str();
            XmlDeserializer deserializer;
            if (deserializer.LoadFromString(compiled->xml)) {
                compiled->content.Deserialize(deserializer);
                compiled->deserializeErrors = deserializer.HasErrors();
            }
            return compiled;
        }

        /// The same screen the way the engine's own front-end writes it, for comparison
        UIScreenContent ReadXml(const String& xml) {
            UIScreenContent content;
            XmlDeserializer deserializer;
            EXPECT_TRUE(deserializer.LoadFromString(xml));
            content.Deserialize(deserializer);
            EXPECT_FALSE(deserializer.HasErrors());
            return content;
        }

        /// A canvas layout of a screen, updated for an output
        struct LaidOut {
            UICanvasLayout layout;
            explicit LaidOut(const UIScreenContent& content, float referenceWidth = 1280.0f, float referenceHeight = 720.0f) {
                layout.root->children = content.elements;
                layout.variants = content.variants;
                layout.params.space = CanvasSpace::Screen;
                layout.params.scaleMode = CanvasScaleMode::ScaleWithScreen;
                layout.params.referenceWidth = referenceWidth;
                layout.params.referenceHeight = referenceHeight;
                layout.params.match = 0.5f;
                layout.params.minScale = 0.7f;
                layout.params.useSafeArea = true;
                layout.Invalidate();
            }

            /// A canvas in the margins of a scene's view (the HUD of a game): the scene's view size is part of the context
            void InSceneView(float width, float height) {
                layout.params.space = CanvasSpace::SceneView;
                viewWidth = width;
                viewHeight = height;
                layout.Invalidate();
            }

            void At(float width, float height) {
                UILayoutContext context;
                context.outputWidth = width;
                context.outputHeight = height;
                context.sceneViewWidth = viewWidth;
                context.sceneViewHeight = viewHeight;
                layout.Update(context);
            }

            float viewWidth = 0.0f;
            float viewHeight = 0.0f;

            [[nodiscard]] const UIElement* Find(const char* name) const {
                return layout.root->FindByName(PoolString::Intern(name));
            }
        };

        void ExpectSameRect(const UIElement* expected, const UIElement* actual, const char* name) {
            ASSERT_NE(expected, nullptr) << name;
            ASSERT_NE(actual, nullptr) << name;
            EXPECT_NEAR(expected->rect.x, actual->rect.x, kTolerance) << name;
            EXPECT_NEAR(expected->rect.y, actual->rect.y, kTolerance) << name;
            EXPECT_NEAR(expected->rect.w, actual->rect.w, kTolerance) << name;
            EXPECT_NEAR(expected->rect.h, actual->rect.h, kTolerance) << name;
        }

        // A HUD (a plate with a score and a Reset button, and a portrait variant), once in the engine's XML and once in HTML + CSS
        constexpr const char* kHudHtml = R"(
<div id="Hud" class="hud">
  <span id="Score">Score: {score}</span>
  <button id="Reset" data-action="GameReset">Reset</button>
</div>)";

        constexpr const char* kHudCss = R"(
.hud    { anchor: top-left; left: 16px; top: 16px; width: 220px; height: 96px; background: #000000A0; }
#Score  { left: 12px; top: 10px; width: 150px; height: 32px; font-size: 28px; }
#Reset  { anchor: bottom-right; right: 12px; bottom: 10px; width: 96px; height: 48px; font-size: 24px; }
button  { background: rgb(40, 90, 60); }
button:hover { background: #3a6; }
@media (orientation: portrait) { .hud { anchor: top; left: 0; width: 90%; } }
)";

        constexpr const char* kHudXml = R"(<ui>
  <elements>
    <element type="UIElement" name="Hud" x="16" y="16" width="220" height="96" color="0,0,0,160" blocksInput="true">
      <children>
        <element type="UIElement" name="Score" x="12" y="10" width="150" height="32" fontSize="28">
          <components>
            <component type="UITextComponent" text="Score: {score}"/>
          </components>
        </element>
        <element type="UIElement" name="Reset" anchor="BottomRight" x="-12" y="-10" width="96" height="48" fontSize="24" color="40,90,60,255" hoverColor="51,170,102,255">
          <components>
            <component type="UITextComponent" text="Reset" align="Center" verticalAlign="Center" wrap="false"/>
            <component type="UIInputClicker" action="GameReset"/>
          </components>
        </element>
      </children>
    </element>
  </elements>
  <variants>
    <variant when="orientation:portrait">
      <overrides><set element="Hud" anchor="Top" x="0" width="90%"/></overrides>
    </variant>
  </variants>
</ui>)";

        // A game's main menu with plain buttons (the HTML compiler writes the composed form, whose layout is the same), and the same menu in HTML + CSS
        constexpr const char* kMenuXml = R"(<ui><elements>
  <element type="UIStack" name="Column" anchor="Center" width="90%" maxWidth="320" height="232" direction="Vertical" spacing="16" crossAlign="Stretch">
    <children>
      <element type="UIElement" name="Title" height="88" fontSize="56">
        <components>
          <component type="UITextComponent" text="Match 3" align="Center" verticalAlign="Center"/>
        </components>
      </element>
      <element type="UIElement" name="Play" height="56" fontSize="28" color="40,90,60,255">
        <components>
          <component type="UITextComponent" text="Play" align="Center" verticalAlign="Center" wrap="false"/>
          <component type="UIInputClicker" action="GamePlay"/>
        </components>
      </element>
      <element type="UIElement" name="Quit" height="56" fontSize="28" color="90,50,50,255">
        <components>
          <component type="UITextComponent" text="Quit" align="Center" verticalAlign="Center" wrap="false"/>
          <component type="UIInputClicker" action="GameQuit"/>
        </components>
      </element>
    </children>
  </element>
</elements></ui>)";

        constexpr const char* kMenuHtml = R"(
<div id="Column">
  <h1 id="Title">Match 3</h1>
  <button id="Play" data-action="GamePlay">Play</button>
  <button id="Quit" data-action="GameQuit">Quit</button>
</div>)";

        constexpr const char* kMenuCss = R"(
#Column { anchor: center; display: flex; flex-direction: column; align-items: stretch; gap: 16px; width: 90%; max-width: 320px; height: 232px; }
#Title  { height: 88px; font-size: 56px; text-align: center; vertical-align: middle; }
button  { height: 56px; font-size: 28px; }
#Play   { background: rgb(40, 90, 60); }
#Quit   { background: rgb(90, 50, 50); }
)";

        // A game's HUD with plain buttons (same note as the menu), and the same HUD in HTML + CSS
        constexpr const char* kGameHudXml = R"(<ui><elements>
  <element type="UIElement" name="Score" x="96" y="12" width="250" height="40" fontSize="28">
    <components>
      <component type="UITextComponent" text="Score: {score}" verticalAlign="Center"/>
    </components>
  </element>
  <element type="UIStack" name="Buttons" anchor="TopRight" x="-96" y="12" width="260" height="48" direction="Horizontal" spacing="12" crossAlign="Stretch">
    <children>
      <element type="UIElement" name="Reset" width="124" height="48" fontSize="24" color="40,90,60,255">
        <components>
          <component type="UITextComponent" text="Reset" align="Center" verticalAlign="Center" wrap="false"/>
          <component type="UIInputClicker" action="GameReset"/>
        </components>
      </element>
      <element type="UIElement" name="Menu" width="124" height="48" fontSize="24" color="70,70,100,255">
        <components>
          <component type="UITextComponent" text="Menu" align="Center" verticalAlign="Center" wrap="false"/>
          <component type="UIInputClicker" action="GameMenu"/>
        </components>
      </element>
    </children>
  </element>
  <element type="UIElement" name="Seed" anchor="BottomLeft" x="96" y="-26" width="300" height="24" fontSize="16">
    <components>
      <component type="UITextComponent" text="seed {seed}" textColor="190,190,190,255"/>
    </components>
  </element>
</elements></ui>)";

        constexpr const char* kGameHudHtml = R"(
<span id="Score">Score: {score}</span>
<div id="Buttons">
  <button id="Reset" data-action="GameReset">Reset</button>
  <button id="Menu" data-action="GameMenu">Menu</button>
</div>
<span id="Seed">seed {seed}</span>)";

        constexpr const char* kGameHudCss = R"(
#Score   { left: 96px; top: 12px; width: 250px; height: 40px; font-size: 28px; vertical-align: middle; }
#Buttons { anchor: top-right; right: 96px; top: 12px; width: 260px; height: 48px; display: flex; gap: 12px; align-items: stretch; }
button   { width: 124px; height: 48px; font-size: 24px; }
#Reset   { background: rgb(40, 90, 60); }
#Menu    { background: rgb(70, 70, 100); }
#Seed    { left: 96px; bottom: 26px; width: 300px; height: 24px; font-size: 16px; color: rgb(190, 190, 190); }
)";

        /// Every attribute of every `element` of @p expected is on the same element of @p actual with the same text, and the other way round: the two XML texts say the same.
        /// Three spellings are the same thing and are not compared: a `UIStack` is a `UIElement` with `layout="Stack"` (the compile writes the second), and a `Vertical`
        /// direction is the default and is not written
        void ExpectSameAttributes(pugi::xml_node expected, pugi::xml_node actual) {
            ASSERT_EQ(String(expected.attribute("name").as_string()), String(actual.attribute("name").as_string()));
            const String name = expected.attribute("name").as_string();
            const auto skipped = [](const pugi::xml_attribute& attribute, const pugi::xml_node& owner) {
                const String key = attribute.name();
                return key == "layout" || (key == "type" && String(attribute.as_string()) == "UIStack" && !owner.attribute("bind")) ||
                       (key == "direction" && String(attribute.as_string()) == "Vertical");
            };
            for (pugi::xml_attribute attribute : expected.attributes()) {
                if (!skipped(attribute, expected)) {
                    EXPECT_EQ(String(attribute.as_string()), String(actual.attribute(attribute.name()).as_string())) << name << "." << attribute.name();
                }
            }
            for (pugi::xml_attribute attribute : actual.attributes()) {
                if (!skipped(attribute, actual) && String(attribute.name()) != "type") {
                    EXPECT_FALSE(expected.attribute(attribute.name()).empty()) << name << " has the extra attribute " << attribute.name();
                }
            }
            pugi::xml_node actualComponent = actual.child("components").first_child();
            for (pugi::xml_node expectedComponent : expected.child("components").children()) {
                ASSERT_TRUE(actualComponent) << name << " lacks the component " << expectedComponent.attribute("type").as_string();
                for (pugi::xml_attribute attribute : expectedComponent.attributes()) {
                    EXPECT_EQ(String(attribute.as_string()), String(actualComponent.attribute(attribute.name()).as_string())) << name << " " << attribute.name();
                }
                for (pugi::xml_attribute attribute : actualComponent.attributes()) {
                    EXPECT_FALSE(expectedComponent.attribute(attribute.name()).empty()) << name << " has the extra component attribute " << attribute.name();
                }
                actualComponent = actualComponent.next_sibling();
            }
            EXPECT_FALSE(actualComponent) << name << " has more components than expected";
            const pugi::xml_node expectedChildren = expected.child("children");
            const pugi::xml_node actualChildren = actual.child("children");
            pugi::xml_node a = actualChildren.first_child();
            for (pugi::xml_node e : expectedChildren.children()) {
                ASSERT_TRUE(a) << name << " lacks a child " << e.attribute("name").as_string();
                ExpectSameAttributes(e, a);
                a = a.next_sibling();
            }
            EXPECT_FALSE(a) << name << " has more children than expected";
        }

        /// The choice panel of UISelectorScreenTest and the settings panel of UISettingsScreenTest as the documents their HTML + CSS compile to (UIScreenFixtures.h)
        const String& SelectorPanelXml() {
            static const String xml = UIWebPanelXml(kSelectorPlate, kSelectorVariants);
            return xml;
        }

        const String& SettingsPanelXml() {
            static const String xml = UIWebPanelXml(kSettingsPlate, kSettingsVariants);
            return xml;
        }
    }  // namespace

    class UIWebTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void TearDown() override {
            CoreManager::GetUIVars().Clear();
            CoreManager::GetUIStrings().Clear();
            CoreManager::GetUIThemes().Clear();
            CoreManager::GetResourceManager().ClearCache();
        }
    };

    // ---- the text forms ------------------------------------------------------------------------------------------------------

    TEST_F(UIWebTest, CssColorsInTheFormsAScreenUses) {
        using UIWebText::ParseColor;
        EXPECT_EQ(ParseColor("#fff")->r, 255);
        EXPECT_EQ(ParseColor("#3a6")->g, 0xAA);
        EXPECT_EQ(ParseColor("#102030")->b, 0x30);
        EXPECT_EQ(ParseColor("#10203040")->a, 0x40);
        const auto rgb = ParseColor("rgb(40, 90, 60)");
        ASSERT_TRUE(rgb);
        EXPECT_EQ(rgb->r, 40);
        EXPECT_EQ(rgb->a, 255);
        EXPECT_EQ(ParseColor("rgba(0,0,0,.5)")->a, 128);
        EXPECT_EQ(ParseColor("rgb(0 0 0 / 50%)")->a, 128);
        EXPECT_EQ(ParseColor("rgb(100%, 0%, 0%)")->r, 255);
        EXPECT_EQ(ParseColor("transparent")->a, 0);
        EXPECT_EQ(ParseColor("WHITE")->g, 255);
        EXPECT_FALSE(ParseColor("not-a-color"));
        EXPECT_FALSE(ParseColor("#12"));
        EXPECT_FALSE(ParseColor("hsl(0, 0%, 0%)"));
    }

    TEST_F(UIWebTest, UrlsLoseTheirQuotes) {
        EXPECT_EQ(*UIWebText::ParseUrl("url(Panel9)"), "Panel9");
        EXPECT_EQ(*UIWebText::ParseUrl("url('ui/panel.png')"), "ui/panel.png");
        EXPECT_EQ(*UIWebText::ParseUrl("URL( \"a b\" )"), "a b");
        EXPECT_FALSE(UIWebText::ParseUrl("Panel9"));
    }

    TEST_F(UIWebTest, WordsAndPartsKeepParenthesesTogether) {
        const auto words = UIWebText::SplitWords("url(a b) rgba(0, 0, 0, .5)  none");
        ASSERT_EQ(words.size(), 3u);
        EXPECT_EQ(words[1], "rgba(0, 0, 0, .5)");
        const auto parts = UIWebText::SplitTopLevel("a; url(x;y); 'p;q'", ';');
        ASSERT_EQ(parts.size(), 3u);
        EXPECT_EQ(parts[1], "url(x;y)");
        EXPECT_EQ(parts[2], "'p;q'");
        EXPECT_EQ(*UIWebText::ParsePixels("12px"), 12.0f);
        EXPECT_EQ(*UIWebText::ParsePixels(" -3 "), -3.0f);
        EXPECT_FALSE(UIWebText::ParsePixels("2em"));
    }

    // ---- the values of the box properties --------------------------------------------------------------------------------------

    TEST_F(UIWebTest, CornerRadiiFollowTheCssOrder) {
        using UIWebText::ParseCornerRadii;
        EXPECT_EQ(*ParseCornerRadii("8px"), UICorners::Uniform(8.0f));
        EXPECT_EQ(*ParseCornerRadii("  12  "), UICorners::Uniform(12.0f));
        EXPECT_EQ(*ParseCornerRadii("0"), UICorners{});
        EXPECT_EQ(*ParseCornerRadii("1px 2px"), (UICorners{1.0f, 2.0f, 1.0f, 2.0f}));
        EXPECT_EQ(*ParseCornerRadii("1px 2px 3px"), (UICorners{1.0f, 2.0f, 3.0f, 2.0f}));
        EXPECT_EQ(*ParseCornerRadii("1px\t2px   3px 4px"), (UICorners{1.0f, 2.0f, 3.0f, 4.0f}));
        EXPECT_EQ(*ParseCornerRadii("999px"), UICorners::Uniform(999.0f));
        EXPECT_FALSE(ParseCornerRadii(""));
        EXPECT_FALSE(ParseCornerRadii("50%"));
        EXPECT_FALSE(ParseCornerRadii("10px / 5px"));
        EXPECT_FALSE(ParseCornerRadii("10px/5px"));
        EXPECT_FALSE(ParseCornerRadii("-1px"));
        EXPECT_FALSE(ParseCornerRadii("1px 2px 3px 4px 5px"));
        EXPECT_FALSE(ParseCornerRadii("2em"));
        EXPECT_FALSE(ParseCornerRadii("round"));
    }

    TEST_F(UIWebTest, BordersTakeAWidthAColorAndAStyleInAnyOrder) {
        using UIWebText::ParseBorder;
        const auto plain = ParseBorder("1px solid #fff");
        ASSERT_TRUE(plain);
        EXPECT_FALSE(plain->none);
        EXPECT_EQ(plain->width, 1.0f);
        EXPECT_EQ(plain->color.r, 255);
        const auto reordered = ParseBorder("  RED   SOLID  3 ");
        ASSERT_TRUE(reordered);
        EXPECT_EQ(reordered->width, 3.0f);
        EXPECT_EQ(reordered->color.r, 255);
        EXPECT_EQ(reordered->color.g, 0);
        const auto noStyle = ParseBorder("rgba(0, 0, 0, .5) 2px");
        ASSERT_TRUE(noStyle);
        EXPECT_EQ(noStyle->width, 2.0f);
        EXPECT_EQ(noStyle->color.a, 128);
        EXPECT_TRUE(ParseBorder("none")->none);
        EXPECT_TRUE(ParseBorder("0")->none);
        EXPECT_TRUE(ParseBorder("0px solid red")->none);
        EXPECT_TRUE(ParseBorder("2px none red")->none);
        EXPECT_FALSE(ParseBorder(""));
        EXPECT_FALSE(ParseBorder("2px dashed red"));
        EXPECT_FALSE(ParseBorder("2px dotted red"));
        EXPECT_FALSE(ParseBorder("-1px solid red"));
        EXPECT_FALSE(ParseBorder("2px solid"));
        EXPECT_FALSE(ParseBorder("solid red"));
        EXPECT_FALSE(ParseBorder("1px 2px red"));
        EXPECT_FALSE(ParseBorder("1px red blue"));
        EXPECT_FALSE(ParseBorder("1px solid solid red"));
        EXPECT_FALSE(ParseBorder("thin solid red"));
    }

    TEST_F(UIWebTest, LinearGradientsHaveTwoStopsAndAnAxis) {
        using UIWebText::ParseLinearGradient;
        const auto plain = ParseLinearGradient("linear-gradient(#112233, #445566)");
        ASSERT_TRUE(plain);
        EXPECT_EQ(plain->direction, UIGradientDirection::Vertical);
        EXPECT_EQ(plain->start.r, 0x11);
        EXPECT_EQ(plain->end.b, 0x66);
        const auto bottom = ParseLinearGradient("linear-gradient(to bottom, red, blue)");
        ASSERT_TRUE(bottom);
        EXPECT_EQ(bottom->direction, UIGradientDirection::Vertical);
        EXPECT_EQ(bottom->start.r, 255);
        EXPECT_EQ(bottom->end.b, 255);
        EXPECT_EQ(ParseLinearGradient("linear-gradient(180deg, red, blue)")->direction, UIGradientDirection::Vertical);
        const auto right = ParseLinearGradient("linear-gradient(to right, red, blue)");
        ASSERT_TRUE(right);
        EXPECT_EQ(right->direction, UIGradientDirection::Horizontal);
        EXPECT_EQ(right->start.r, 255);
        const auto ninety = ParseLinearGradient("linear-gradient(90deg, red, blue)");
        ASSERT_TRUE(ninety);
        EXPECT_EQ(ninety->direction, UIGradientDirection::Horizontal);
        EXPECT_EQ(ninety->start.r, 255);

        // To top and to left run against the axis of the attribute: the colors swap
        for (const char* text : {"linear-gradient(to top, red, blue)", "linear-gradient(0deg, red, blue)"}) {
            const auto top = ParseLinearGradient(text);
            ASSERT_TRUE(top) << text;
            EXPECT_EQ(top->direction, UIGradientDirection::Vertical) << text;
            EXPECT_EQ(top->start.b, 255) << text;
            EXPECT_EQ(top->end.r, 255) << text;
        }
        for (const char* text : {"linear-gradient(to left, red, blue)", "linear-gradient(270deg, red, blue)"}) {
            const auto left = ParseLinearGradient(text);
            ASSERT_TRUE(left) << text;
            EXPECT_EQ(left->direction, UIGradientDirection::Horizontal) << text;
            EXPECT_EQ(left->start.b, 255) << text;
            EXPECT_EQ(left->end.r, 255) << text;
        }

        const auto stops = ParseLinearGradient("  LINEAR-GRADIENT( To   Right ,  rgba(1, 2, 3, .5) ,rgb(4 5 6) )  ");
        ASSERT_TRUE(stops);
        EXPECT_EQ(stops->direction, UIGradientDirection::Horizontal);
        EXPECT_EQ(stops->start.g, 2);
        EXPECT_EQ(stops->start.a, 128);
        EXPECT_EQ(stops->end.b, 6);

        EXPECT_FALSE(ParseLinearGradient(""));
        EXPECT_FALSE(ParseLinearGradient("red"));
        EXPECT_FALSE(ParseLinearGradient("radial-gradient(red, blue)"));
        EXPECT_FALSE(ParseLinearGradient("linear-gradient(red, green, blue)"));
        EXPECT_FALSE(ParseLinearGradient("linear-gradient(to right, red, green, blue)"));
        EXPECT_FALSE(ParseLinearGradient("linear-gradient(red)"));
        EXPECT_FALSE(ParseLinearGradient("linear-gradient(to right, red)"));
        EXPECT_FALSE(ParseLinearGradient("linear-gradient(45deg, red, blue)"));
        EXPECT_FALSE(ParseLinearGradient("linear-gradient(to top right, red, blue)"));
        EXPECT_FALSE(ParseLinearGradient("linear-gradient(red 20%, blue)"));
        EXPECT_FALSE(ParseLinearGradient("linear-gradient(red, blue 80%)"));
        EXPECT_FALSE(ParseLinearGradient("linear-gradient(red, nonsense)"));
        EXPECT_FALSE(ParseLinearGradient("linear-gradient(red, blue"));
    }

    TEST_F(UIWebTest, BoxShadowsHaveOneOrTwoLayersAndAColor) {
        using UIWebText::ParseBoxShadows;
        const auto simple = ParseBoxShadows("2px 4px #000");
        ASSERT_TRUE(simple);
        ASSERT_EQ(simple->count, 1u);
        EXPECT_EQ(simple->layers[0].offsetX, 2.0f);
        EXPECT_EQ(simple->layers[0].offsetY, 4.0f);
        EXPECT_EQ(simple->layers[0].blur, 0.0f);
        EXPECT_EQ(simple->layers[0].spread, 0.0f);
        EXPECT_EQ(simple->layers[0].color.a, 255);
        const auto blurred = ParseBoxShadows("0 2px 8px rgba(0, 0, 0, .5)");
        ASSERT_TRUE(blurred);
        EXPECT_EQ(blurred->layers[0].blur, 8.0f);
        EXPECT_EQ(blurred->layers[0].color.a, 128);
        const auto spread = ParseBoxShadows("0 0 6px -2px #fff");
        ASSERT_TRUE(spread);
        EXPECT_EQ(spread->layers[0].spread, -2.0f);
        const auto colorFirst = ParseBoxShadows("red 1px 2px 3px 4px");
        ASSERT_TRUE(colorFirst);
        EXPECT_EQ(colorFirst->layers[0].color.r, 255);
        EXPECT_EQ(colorFirst->layers[0].offsetY, 2.0f);
        EXPECT_EQ(colorFirst->layers[0].spread, 4.0f);

        // Two layers, in the order of the text; the comma inside rgba() does not split
        const auto two = ParseBoxShadows(" 0 0 12px rgba(255, 200, 0, .5) ,  0 3px 0 #000 ");
        ASSERT_TRUE(two);
        ASSERT_EQ(two->count, 2u);
        EXPECT_EQ(two->layers[0].blur, 12.0f);
        EXPECT_EQ(two->layers[0].color.g, 200);
        EXPECT_EQ(two->layers[1].offsetY, 3.0f);
        EXPECT_EQ(two->layers[1].color.a, 255);

        const auto three = ParseBoxShadows("0 0 1px red, 0 0 2px green, 0 0 3px blue");
        ASSERT_TRUE(three);
        EXPECT_EQ(three->count, 3u);
        EXPECT_EQ(three->layers[1].blur, 2.0f);

        const auto none = ParseBoxShadows("  NONE ");
        ASSERT_TRUE(none);
        EXPECT_EQ(none->count, 0u);

        EXPECT_FALSE(ParseBoxShadows(""));
        EXPECT_FALSE(ParseBoxShadows("inset 0 0 4px red"));
        EXPECT_FALSE(ParseBoxShadows("0 0 4px red inset"));
        EXPECT_FALSE(ParseBoxShadows("0 0 4px"));
        EXPECT_FALSE(ParseBoxShadows("4px"));
        EXPECT_FALSE(ParseBoxShadows("1px 2px 3px 4px 5px red"));
        EXPECT_FALSE(ParseBoxShadows("0 0 -4px red"));
        EXPECT_FALSE(ParseBoxShadows("0 0 4% red"));
        EXPECT_FALSE(ParseBoxShadows("0 0 4px red blue"));
        EXPECT_FALSE(ParseBoxShadows("0 0 4px red,"));
        EXPECT_FALSE(ParseBoxShadows("0 0 1px red, 0 0 2px green, inset 0 0 3px blue"));
    }

    // ---- the HTML reader -----------------------------------------------------------------------------------------------------

    TEST_F(UIWebTest, HtmlTagsAttributesAndText) {
        UIWebReport report;
        const auto doc = UIHtmlParser::Parse(R"(<DIV id="a" class='x  y' data-n=5 hidden>Hi <b>there</b></DIV>)", report);
        EXPECT_FALSE(report.HasIssues());
        ASSERT_GE(doc.nodes.size(), 4u);
        const UIHtmlNode& div = doc.nodes[doc.nodes[0].children.at(0)];
        EXPECT_EQ(div.tag, "div");
        EXPECT_EQ(Require(div.FindAttribute("id")), "a");
        EXPECT_EQ(Require(div.FindAttribute("data-n")), "5");
        EXPECT_TRUE(div.HasAttribute("hidden"));
        EXPECT_TRUE(div.HasClass("x"));
        EXPECT_TRUE(div.HasClass("y"));
        EXPECT_FALSE(div.HasClass("z"));
        ASSERT_EQ(div.children.size(), 2u);
        EXPECT_EQ(doc.nodes[div.children[0]].text, "Hi ");
        EXPECT_EQ(doc.nodes[div.children[1]].tag, "b");
    }

    TEST_F(UIWebTest, HtmlEntitiesAreDecoded) {
        UIWebReport report;
        const auto doc = UIHtmlParser::Parse(R"(<p title="a &amp; b">1 &lt; 2 &#65;&#x42; &unknown; &copy</p>)", report);
        const UIHtmlNode& p = doc.nodes[doc.nodes[0].children.at(0)];
        EXPECT_EQ(Require(p.FindAttribute("title")), "a & b");
        EXPECT_EQ(doc.nodes[p.children.at(0)].text, "1 < 2 AB &unknown; &copy");
    }

    TEST_F(UIWebTest, AnHtmlEntityLongerThanTheLimitStaysAsWritten) {
        UIWebReport report;
        const auto doc = UIHtmlParser::Parse("<p>&#x0000041; &#x00000041;</p>", report);
        const UIHtmlNode& p = doc.nodes[doc.nodes[0].children.at(0)];
        EXPECT_EQ(doc.nodes[p.children.at(0)].text, "A &#x00000041;");
    }

    TEST_F(UIWebTest, AnInheritedValueThatIsNotUnderstoodLeavesTheEarlierOneInEffect) {
        const auto compiled = Compile(R"(<div id="a"><div id="b"><span id="t">T</span></div></div>)", "#a { color: #ff0000; color: bogus }");
        EXPECT_EQ(compiled->ComponentAttr("t", "UITextComponent", "textColor"), "255,0,0,255");
    }

    TEST_F(UIWebTest, HtmlVoidElementsCommentsAndDoctype) {
        UIWebReport report;
        const auto doc = UIHtmlParser::Parse("<!DOCTYPE html><!-- a <b> comment -->\n<div><img src=\"x\"><br><span>t</span></div>", report);
        EXPECT_FALSE(report.HasIssues());
        const UIHtmlNode* div = nullptr;
        for (const UIHtmlNode& node : doc.nodes) {
            if (node.tag == "div") {
                div = &node;
            }
        }
        ASSERT_NE(div, nullptr);
        ASSERT_EQ(div->children.size(), 3u) << "img and br have no children and do not swallow the span";
        EXPECT_EQ(doc.nodes[div->children[0]].tag, "img");
        EXPECT_EQ(doc.nodes[div->children[1]].tag, "br");
        EXPECT_EQ(doc.nodes[div->children[2]].tag, "span");
    }

    TEST_F(UIWebTest, StyleTextIsRawAndLinesAreCounted) {
        UIWebReport report;
        const auto doc = UIHtmlParser::Parse("<style>\n a > b { c: d; }\n</style>\n<div>\n</div>\n<p>x</p>", report);
        const UIHtmlNode* style = nullptr;
        const UIHtmlNode* p = nullptr;
        for (const UIHtmlNode& node : doc.nodes) {
            if (node.tag == "style") {
                style = &node;
            } else if (node.tag == "p") {
                p = &node;
            }
        }
        ASSERT_NE(style, nullptr);
        ASSERT_NE(p, nullptr);
        EXPECT_EQ(doc.nodes[style->children.at(0)].text, "\n a > b { c: d; }\n");
        EXPECT_EQ(style->line, 1u);
        EXPECT_EQ(p->line, 6u);
    }

    TEST_F(UIWebTest, HtmlThatIsNotClosedIsReported) {
        UIWebReport report;
        const auto doc = UIHtmlParser::Parse("<div><span>a</div></p><b>", report);
        EXPECT_FALSE(doc.nodes.empty());
        EXPECT_EQ(report.issues.size(), 2u);
        EXPECT_TRUE(report.issues[0].message.find("</p>") != String::npos);
        EXPECT_TRUE(report.issues[1].message.find("<b>") != String::npos);
    }

    // ---- the CSS reader ------------------------------------------------------------------------------------------------------

    TEST_F(UIWebTest, CssRulesSelectorsAndSpecificity) {
        UIWebReport report;
        UICssSheet sheet;
        UICssParser::ParseInto(sheet, "/* c */ a, #b.c:hover, div > span p { x: 1; y: 2 !important ; }\n.d{z:3}", "css", 1, report);
        EXPECT_FALSE(report.HasIssues()) << report.issues[0].message.c_str();
        ASSERT_EQ(sheet.rules.size(), 2u);
        const UICssRule& first = sheet.rules[0];
        ASSERT_EQ(first.selectors.size(), 3u);
        EXPECT_EQ(first.selectors[0].specificity, 1u);
        EXPECT_EQ(first.selectors[1].specificity, (1u << 16) | (2u << 8));
        EXPECT_EQ(first.selectors[1].compounds[0].pseudo, UICssPseudo::Hover);
        ASSERT_EQ(first.selectors[2].compounds.size(), 3u);
        EXPECT_EQ(first.selectors[2].compounds[1].combinator, UICssCombinator::Child);
        EXPECT_EQ(first.selectors[2].compounds[2].combinator, UICssCombinator::Descendant);
        ASSERT_EQ(first.declarations.size(), 2u);
        EXPECT_FALSE(first.declarations[0].important);
        EXPECT_TRUE(first.declarations[1].important);
        EXPECT_EQ(first.declarations[1].value, "2");
        EXPECT_EQ(sheet.rules[1].declarations[0].line, 2u);
    }

    TEST_F(UIWebTest, CssDeclarationValuesMayHoldSemicolonsInParentheses) {
        UIWebReport report;
        UICssSheet sheet;
        UICssParser::ParseInto(sheet, "a { background: url(data:image/png;base64,AAA) no-repeat; color: red }", "css", 1, report);
        ASSERT_EQ(sheet.rules.size(), 1u);
        ASSERT_EQ(sheet.rules[0].declarations.size(), 2u);
        EXPECT_EQ(sheet.rules[0].declarations[0].value, "url(data:image/png;base64,AAA) no-repeat");
    }

    TEST_F(UIWebTest, MediaQueriesBecomeVariantConditions) {
        UIWebReport report;
        UICssSheet sheet;
        UICssParser::ParseInto(sheet,
                               "@media (orientation: portrait) { a { x: 1 } }"
                               "@media screen and (min-width: 600px) and (max-width: 900px), (min-aspect-ratio: 16/9) { b { x: 2 } }",
                               "css", 1, report);
        EXPECT_FALSE(report.HasIssues()) << report.issues[0].message.c_str();
        ASSERT_EQ(sheet.medias.size(), 2u);
        EXPECT_EQ(sheet.medias[0].alternatives.at(0).orientation, UIOrientation::Portrait);
        ASSERT_EQ(sheet.medias[1].alternatives.size(), 2u);
        EXPECT_EQ(sheet.medias[1].alternatives[0].minWidth, 600.0f);
        EXPECT_EQ(sheet.medias[1].alternatives[0].maxWidth, 900.0f);
        EXPECT_NEAR(sheet.medias[1].alternatives[1].minAspect, 16.0f / 9.0f, 1e-4f);
        ASSERT_EQ(sheet.rules.size(), 2u);
        EXPECT_EQ(sheet.rules[0].media, 0);
        EXPECT_EQ(sheet.rules[1].media, 1);
    }

    TEST_F(UIWebTest, WhatIsOutsideTheSubsetIsReportedAndTheRestStays) {
        UIWebReport report;
        UICssSheet sheet;
        UICssParser::ParseInto(sheet,
                               "@import url(x.css);\n"
                               "@keyframes k { from { a: b } to { a: c } }\n"
                               "a[href], b + c, d:first-child, e::before, ok { x: 1 }\n"
                               "@media print { p { x: 1 } }\n"
                               "@media (min-width: 10em) { p { x: 1 } }\n"
                               "@media (color) { p { x: 1 } }\n",
                               "css", 1, report);
        ASSERT_EQ(sheet.rules.size(), 1u) << "only 'ok' survives";
        EXPECT_EQ(sheet.rules[0].selectors.size(), 1u);
        EXPECT_EQ(sheet.rules[0].selectors[0].compounds[0].tag, "ok");
        EXPECT_TRUE(sheet.medias.empty());
        // @import, @keyframes, four selectors, three media queries
        EXPECT_EQ(report.issues.size(), 9u);
    }

    // ---- one screen, two front-ends ------------------------------------------------------------------------------------------

    TEST_F(UIWebTest, TheHudInHtmlAndCssBuildsTheTreeOfTheXml) {
        const auto compiled = Compile(kHudHtml, kHudCss);
        ASSERT_FALSE(compiled->deserializeErrors) << compiled->xml.c_str();
        EXPECT_FALSE(compiled->report.HasIssues()) << compiled->report.issues[0].message.c_str() << " / " << compiled->xml.c_str();

        const UIScreenContent expected = ReadXml(kHudXml);
        ExpectSameElements(expected.elements, compiled->content.elements);
        EXPECT_TRUE(expected.variants == compiled->content.variants) << compiled->xml.c_str();

        const auto* score = Require(compiled->Element("Score")).GetComponent<UITextComponent>();
        ASSERT_NE(score, nullptr);
        EXPECT_EQ(score->text, "Score: {score}");
        const UIElement* reset = compiled->Element("Reset");
        ASSERT_NE(reset, nullptr);
        ASSERT_NE(reset->GetComponent<UITextComponent>(), nullptr);
        ASSERT_NE(reset->GetComponent<UIInputClicker>(), nullptr);
        EXPECT_EQ(Require(reset->GetComponent<UITextComponent>()).text, "Reset");
        EXPECT_EQ(Require(reset->GetComponent<UIInputClicker>()).action.ToStringView(), "GameReset");
        EXPECT_EQ(reset->hoverColor.r, 51);
        EXPECT_EQ(reset->hoverColor.g, 170);
        EXPECT_EQ(compiled->report.elements, 3u);
        EXPECT_EQ(compiled->report.variants, 1u);
        EXPECT_EQ(compiled->report.mediaBlocks, 1u);
    }

    TEST_F(UIWebTest, TheHudInHtmlLaysOutLikeTheXml) {
        const auto compiled = Compile(kHudHtml, kHudCss);
        LaidOut web(compiled->content);
        const UIScreenContent expectedContent = ReadXml(kHudXml);
        LaidOut xml(expectedContent);
        for (const auto& [width, height] : {Pair<float, float>{1280.0f, 720.0f}, {640.0f, 360.0f}, {720.0f, 1280.0f}, {480.0f, 480.0f}, {2560.0f, 1080.0f}}) {
            web.At(width, height);
            xml.At(width, height);
            for (const char* name : {"Hud", "Score", "Reset"}) {
                SCOPED_TRACE(Format("{} at {}x{}", name, width, height).c_str());
                ExpectSameRect(xml.Find(name), web.Find(name), name);
            }
        }
    }

    TEST_F(UIWebTest, TheMenuInHtmlAndCssLaysOutLikeTheShippedXml) {
        const auto compiled = Compile(kMenuHtml, kMenuCss);
        ASSERT_FALSE(compiled->deserializeErrors) << compiled->xml.c_str();
        EXPECT_FALSE(compiled->report.HasIssues()) << compiled->report.issues[0].message.c_str() << " / " << compiled->xml.c_str();

        const UIScreenContent shipped = ReadXml(kMenuXml);
        LaidOut web(compiled->content);
        LaidOut xml(shipped);
        for (const auto& [width, height] : {Pair<float, float>{1280.0f, 720.0f}, {640.0f, 360.0f}, {720.0f, 1280.0f}, {480.0f, 480.0f}, {3840.0f, 1080.0f}}) {
            web.At(width, height);
            xml.At(width, height);
            for (const char* name : {"Column", "Title", "Play", "Quit"}) {
                SCOPED_TRACE(Format("{} at {}x{}", name, width, height).c_str());
                ExpectSameRect(xml.Find(name), web.Find(name), name);
            }
        }
        const auto* title = Require(compiled->Element("Title")).GetComponent<UITextComponent>();
        ASSERT_NE(title, nullptr);
        EXPECT_EQ(title->align, TextAlign::Center);
        EXPECT_EQ(title->verticalAlign, UIVerticalAlign::Center);
        EXPECT_EQ(Require(compiled->Element("Column")).layout, UILayoutKind::Stack);
    }

    TEST_F(UIWebTest, TheMenuInHtmlPassesTheSizeMatrix) {
        const auto compiled = Compile(kMenuHtml, kMenuCss);
        LaidOut web(compiled->content);
        UILayoutValidatorOptions options;
        options.minTouchSize = CoreManager::GetUIEnvironment().GetSettings().minTouchSize;
        const auto failures = ValidateOnMatrix(web.layout, options);
        EXPECT_TRUE(failures.empty()) << DescribeMatrixFailures(failures).c_str();
    }

    TEST_F(UIWebTest, TheGameHudInHtmlLaysOutLikeTheShippedXml) {
        const auto compiled = Compile(kGameHudHtml, kGameHudCss);
        ASSERT_FALSE(compiled->deserializeErrors) << compiled->xml.c_str();
        EXPECT_FALSE(compiled->report.HasIssues()) << compiled->report.issues[0].message.c_str() << " / " << compiled->xml.c_str();

        const UIScreenContent shipped = ReadXml(kGameHudXml);
        LaidOut web(compiled->content);
        LaidOut xml(shipped);
        web.InSceneView(712.0f, 672.0f);
        xml.InSceneView(712.0f, 672.0f);
        for (const auto& [width, height] : {Pair<float, float>{1280.0f, 720.0f}, {480.0f, 480.0f}, {720.0f, 1280.0f}, {2560.0f, 1080.0f}}) {
            web.At(width, height);
            xml.At(width, height);
            for (const char* name : {"Score", "Buttons", "Reset", "Menu", "Seed"}) {
                SCOPED_TRACE(Format("{} at {}x{}", name, width, height).c_str());
                ExpectSameRect(xml.Find(name), web.Find(name), name);
            }
        }
        EXPECT_EQ(Require(Require(compiled->Element("Seed")).GetComponent<UITextComponent>()).textColor.r, 190);
    }

    TEST_F(UIWebTest, TheGameHudInHtmlPassesTheSizeMatrixInTheMarginsOfItsView) {
        constexpr float kViewWidth = 712.0f;
        constexpr float kViewHeight = 672.0f;
        const auto compiled = Compile(kGameHudHtml, kGameHudCss);
        LaidOut web(compiled->content);
        web.InSceneView(kViewWidth, kViewHeight);
        // The longest words the game can show
        CoreManager::GetUIVars().Set("score"_intern, 99999999);
        CoreManager::GetUIVars().Set("seed"_intern, 4294967295u);
        UILayoutValidatorOptions options;
        options.minTouchSize = CoreManager::GetUIEnvironment().GetSettings().minTouchSize;
        UILayoutContext base;
        base.sceneViewWidth = kViewWidth;
        base.sceneViewHeight = kViewHeight;
        const auto failures = ValidateOnMatrix(web.layout, options, base);
        EXPECT_TRUE(failures.empty()) << DescribeMatrixFailures(failures).c_str();
    }

    // ---- choice groups -------------------------------------------------------------------------------------------------------

    TEST_F(UIWebTest, ThePanelInHtmlAndCssBuildsTheElementsOfTheXml) {
        const auto compiled = Compile(kSelectorHtml, kSelectorCss);
        ASSERT_FALSE(compiled->deserializeErrors) << compiled->xml.c_str();
        EXPECT_FALSE(compiled->report.HasIssues()) << compiled->report.issues[0].message.c_str() << " / " << compiled->xml.c_str();

        pugi::xml_document reference;
        ASSERT_TRUE(reference.load_string(SelectorPanelXml().c_str()));
        ExpectSameAttributes(reference.child("ui").child("elements").child("element"), compiled->document.child("ui").child("elements").child("element"));

        const UIScreenContent expected = ReadXml(SelectorPanelXml());
        ExpectSameElementsAsCompiled(expected.elements, compiled->content.elements);
        EXPECT_TRUE(expected.variants == compiled->content.variants) << compiled->xml.c_str();
        EXPECT_EQ(compiled->report.variants, 1u);

        const auto* level = Require(compiled->Element("Level")).Cast<UISegmented>();
        ASSERT_NE(level, nullptr) << "a data-widget=\"segmented\" div is a UISegmented";
        EXPECT_EQ(level->bind.ToStringView(), "opponentLevel");
        EXPECT_EQ(level->layout, UILayoutKind::Stack);
        const UIElement* max = compiled->Element("LevelMax");
        ASSERT_NE(max, nullptr);
        const auto* clicker = max->GetComponent<UIInputClicker>();
        ASSERT_NE(clicker, nullptr) << "a segment is a button with a clicker";
        EXPECT_EQ(clicker->value.ToStringView(), "max");
        EXPECT_EQ(clicker->action.ToStringView(), "SelectorLevel");
        EXPECT_EQ(max->selectedColor.r, 110);
        EXPECT_EQ(max->selectedColor.g, 130);
        EXPECT_EQ(max->selectedColor.b, 200);
        EXPECT_EQ(max->hoverColor.a, 0) << "only :checked was written, so the hover color stays derived";
    }

    TEST_F(UIWebTest, ThePanelInHtmlLaysOutLikeTheXmlInLandscapeAndPortrait) {
        const auto compiled = Compile(kSelectorHtml, kSelectorCss);
        ASSERT_FALSE(compiled->deserializeErrors) << compiled->xml.c_str();
        const UIScreenContent expectedContent = ReadXml(SelectorPanelXml());
        // A landscape view of a square play area (the portrait variant is off) and a portrait view (the variant is on)
        for (const auto& [viewWidth, viewHeight] : {Pair<float, float>{840.0f, 800.0f}, {560.0f, 840.0f}}) {
            LaidOut web(compiled->content);
            LaidOut xml(expectedContent);
            web.InSceneView(viewWidth, viewHeight);
            xml.InSceneView(viewWidth, viewHeight);
            for (const auto& [width, height] : {Pair<float, float>{1280.0f, 720.0f}, {640.0f, 360.0f}, {720.0f, 1280.0f}, {480.0f, 480.0f}, {2560.0f, 1080.0f}}) {
                web.At(width, height);
                xml.At(width, height);
                for (const char* name : kSelectorPlateNames) {
                    SCOPED_TRACE(Format("{} in a {}x{} view at {}x{}", name, viewWidth, viewHeight, width, height).c_str());
                    ExpectSameRect(xml.Find(name), web.Find(name), name);
                }
            }
        }
        // The portrait variant really changed the shape: the rows are taller in portrait than in landscape (each view lays the shared elements out in turn)
        const struct {
            float viewWidth;
            float viewHeight;
            float rowHeight;
        } shapes[] = {{840.0f, 800.0f, 56.0f}, {560.0f, 840.0f, 96.0f}};
        for (const auto& shape : shapes) {
            LaidOut web(compiled->content);
            web.InSceneView(shape.viewWidth, shape.viewHeight);
            web.At(1280.0f, 720.0f);
            EXPECT_FLOAT_EQ(Require(web.Find("LevelRow")).rect.h, shape.rowHeight) << shape.viewWidth;
        }
    }

    TEST_F(UIWebTest, ThePanelInHtmlFollowsTheVariablesAndPassesItsClicksOn) {
        const auto compiled = Compile(kSelectorHtml, kSelectorCss);
        auto* color = Require(compiled->Element("Color")).Cast<UISegmented>();
        UIElement* white = compiled->Element("ColorWhite");
        UIElement* black = compiled->Element("ColorBlack");
        ASSERT_TRUE(color != nullptr && white != nullptr && black != nullptr);
        color->SyncChildren();
        EXPECT_FALSE(white->selected || black->selected) << "an unset variable selects nothing";
        CoreManager::GetUIVars().Set("opponentColor"_intern, "black");
        color->SyncChildren();
        EXPECT_FALSE(white->selected);
        EXPECT_TRUE(black->selected);
        EXPECT_EQ(color->GetSelectedValue(), "black");
    }

    TEST_F(UIWebTest, ASegmentedGroupTakesDisabledFromTheAttribute) {
        const auto compiled = Compile(R"(<div id="g" data-widget="segmented" data-bind="v" disabled><button id="a" data-value="x">A</button></div>)", "div { display: flex; height: 56px }");
        EXPECT_EQ(compiled->Attr("g", "disabled"), "true");
        EXPECT_EQ(compiled->Attr("g", "bind"), "v");
        EXPECT_EQ(compiled->ComponentAttr("a", "UIInputClicker", "disabled"), "") << "the group greys its buttons at run time, the button is not disabled itself";
        EXPECT_EQ(compiled->ComponentAttr("a", "UIInputClicker", "value"), "x");
        EXPECT_FALSE(compiled->report.HasIssues()) << compiled->report.issues[0].message.c_str();
        auto* group = Require(compiled->Element("g")).Cast<UISegmented>();
        ASSERT_NE(group, nullptr);
        EXPECT_TRUE(group->disabled);
        group->SyncChildren();
        EXPECT_TRUE(Require(compiled->Element("a")).groupDisabled);
    }

    TEST_F(UIWebTest, CheckedAndHoverOnOneButton) {
        const auto compiled = Compile(R"(<button id="b" data-action="Go" data-value="v">Go</button>)",
                                      "button { background: #202020 } button:hover { background: #303030 } button:checked { background: #405060 } button:active { background: #101010 }");
        EXPECT_EQ(compiled->Attr("b", "color"), "32,32,32,255");
        EXPECT_EQ(compiled->Attr("b", "hoverColor"), "48,48,48,255");
        EXPECT_EQ(compiled->Attr("b", "selectedColor"), "64,80,96,255");
        EXPECT_EQ(compiled->Attr("b", "pressedColor"), "16,16,16,255");
        EXPECT_EQ(compiled->ComponentAttr("b", "UIInputClicker", "value"), "v");
        EXPECT_TRUE(compiled->report.issues.empty());

        // `:checked` counts as a class: a longer selector wins over a plain one, the order breaks ties
        const auto specific =
            Compile(R"(<button id="b" class="c">Go</button>)", "button:checked { background: #111111 } button.c:checked { background: #222222 } button:checked { background: #333333 }");
        EXPECT_EQ(specific->Attr("b", "selectedColor"), "34,34,34,255");
        const auto onlyChecked = Compile(R"(<button id="b">Go</button>)", "button:checked { background: #111111 }");
        EXPECT_FALSE(onlyChecked->Has("b", "color")) << "a state rule changes nothing of the base look";
        EXPECT_EQ(onlyChecked->Attr("b", "selectedColor"), "17,17,17,255");
    }

    TEST_F(UIWebTest, ACheckedRuleCanChangeOnlyTheBackgroundOfAButton) {
        const auto compiled = Compile(R"(<button id="b">Go</button><div id="d"></div>)", "button:checked { background: #111111; font-size: 30px } div:checked { background: #222222 }");
        EXPECT_EQ(compiled->IssuesMentioning("'fontSize' of a <button>"), 1u);
        EXPECT_EQ(compiled->IssuesMentioning("'color' of a <div>"), 1u) << "the :checked rule of a div has no button to change";
        EXPECT_EQ(compiled->Attr("b", "selectedColor"), "17,17,17,255");
    }

    TEST_F(UIWebTest, ChoiceGroupsOutsideTheSubsetAreReported) {
        const auto unknown = Compile(R"(<div id="g" data-widget="dropdown"></div>)");
        EXPECT_EQ(unknown->IssuesMentioning("data-widget=\"dropdown\" is not supported"), 1u);
        EXPECT_EQ(unknown->IssuesMentioning("\"segmented\", \"toggle\", \"slider\", \"progress\", \"pages\", \"list\", \"table\", \"tree\", \"windows\" and \"chart\""), 1u)
            << "the message names every widget";
        EXPECT_EQ(unknown->Find("g").attribute("type").as_string(), String("UIElement"));

        const auto bind = Compile(R"(<div id="g" data-bind="v"></div><button id="b" data-bind="w">B</button>)");
        EXPECT_EQ(bind->IssuesMentioning("data-bind only applies"), 1u) << "one message for both, like every issue";
        EXPECT_FALSE(bind->Has("g", "bind"));
        EXPECT_FALSE(bind->Has("b", "bind"));

        const auto noFlex = Compile(R"(<div id="g" data-widget="segmented" data-bind="v"><button id="a" data-value="x">A</button></div>)");
        EXPECT_EQ(noFlex->IssuesMentioning("needs display: flex"), 1u);
        EXPECT_EQ(noFlex->Attr("g", "bind"), "v");
        EXPECT_EQ(noFlex->Find("g").attribute("type").as_string(), String("UISegmented"));
        const auto flex = Compile(R"(<div id="g" data-widget="segmented"><button>A</button></div>)", "div { display: flex }");
        EXPECT_EQ(flex->IssuesMentioning("needs display: flex"), 0u);

        const auto value = Compile(R"(<div id="g" data-value="x"></div>)");
        EXPECT_EQ(value->IssuesMentioning("data-value only applies to a <button>"), 1u);
        EXPECT_FALSE(value->Has("g", "value"));
        const auto onButton = Compile(R"(<button id="b" data-widget="segmented">B</button>)");
        EXPECT_EQ(onButton->IssuesMentioning("on a <button> is left out"), 1u);
        EXPECT_EQ(onButton->Find("b").attribute("type").as_string(), String("UIElement")) << "a button that is no segment is composed";

        const auto upper = Compile(R"(<div id="g" data-widget="Segmented"></div>)", "div { display: flex }");
        EXPECT_EQ(upper->Find("g").attribute("type").as_string(), String("UISegmented"));
        EXPECT_TRUE(upper->report.issues.empty());
    }

    TEST_F(UIWebTest, AChoiceGroupKeepsItsCounters) {
        const auto compiled =
            Compile(R"(<div id="g" data-widget="segmented" data-bind="v"><button id="a" data-value="x">A</button><button id="b" data-value="y">B</button></div>)", "div { display: flex }");
        EXPECT_EQ(compiled->report.elements, 3u);
        EXPECT_EQ(compiled->report.rules, 1u);
        EXPECT_EQ(compiled->report.declarations, 1u);
    }

    TEST_F(UIWebTest, AWindowLayerAndTheButtonsOfItsWindowsComeFromHtml) {
        const auto compiled = Compile(R"(<button id="open" data-open="shop">Shop</button>
<div id="windows" data-widget="windows" data-dim-time="0.5" data-preview="shop">
  <div id="shop" class="window"><button id="buy" data-action="Buy" data-close="shop" data-open="reward">Buy</button><span id="cross" data-close="shop">X</span></div>
  <div id="reward" class="window">Reward</div>
</div>)",
                                      "#windows { -be-dim-color: #000000 } .window { anchor: center; width: 200px; height: 100px }");
        EXPECT_TRUE(compiled->report.issues.empty()) << compiled->xml.c_str();
        EXPECT_FALSE(compiled->deserializeErrors);

        EXPECT_EQ(compiled->Attr("windows", "type"), "UIWindowLayer");
        EXPECT_EQ(compiled->Attr("windows", "anchor"), "Stretch");
        EXPECT_EQ(compiled->Attr("windows", "dimFade"), "0.5");
        EXPECT_EQ(compiled->Attr("windows", "preview"), "shop");
        const UIElement* layer = compiled->Element("windows");
        ASSERT_NE(layer, nullptr);
        ASSERT_NE(layer->AsWindowLayer(), nullptr);
        EXPECT_EQ(layer->AsWindowLayer()->dimColor, (UIColor{0, 0, 0, 255}));

        EXPECT_EQ(compiled->ComponentAttr("open", "UIWindowButtonComponent", "open"), "shop");
        EXPECT_FALSE(compiled->HasComponentAttr("open", "UIWindowButtonComponent", "close"));
        EXPECT_EQ(compiled->ComponentAttr("buy", "UIWindowButtonComponent", "open"), "reward");
        EXPECT_EQ(compiled->ComponentAttr("buy", "UIWindowButtonComponent", "close"), "shop");
        EXPECT_EQ(compiled->ComponentAttr("buy", "UIInputClicker", "action"), "Buy");
        EXPECT_EQ(compiled->ComponentAttr("cross", "UIWindowButtonComponent", "close"), "shop");
        EXPECT_FALSE(compiled->Has("open", "windowOpen")) << "the keys of the component are no attributes of the element";

        const auto placed = Compile(R"(<div id="w" data-widget="windows"><div id="a">A</div></div>)", "#w { left: 4px; top: 4px; width: 100px; height: 100px }");
        EXPECT_FALSE(placed->Has("w", "anchor")) << "a layer the style places is not stretched";
    }

    TEST_F(UIWebTest, MisusedWindowAttributesAreReported) {
        const auto toggle = Compile(R"(<div id="t" data-widget="toggle" data-bind="v" data-open="shop"><span>On</span></div>)");
        EXPECT_EQ(toggle->IssuesMentioning("data-open only applies"), 1u);
        EXPECT_FALSE(toggle->Component("t", "UIWindowButtonComponent"));

        const auto empty = Compile(R"(<button id="b" data-close="">B</button>)");
        EXPECT_EQ(empty->IssuesMentioning("data-close needs the id of a window"), 1u);
        EXPECT_FALSE(empty->Component("b", "UIWindowButtonComponent"));

        const auto elsewhere = Compile(R"(<div id="g" data-dim-time="1" data-preview="a">G</div>)", "div { -be-dim-color: #112233 }");
        EXPECT_EQ(elsewhere->IssuesMentioning("data-dim-time only applies"), 1u);
        EXPECT_EQ(elsewhere->IssuesMentioning("data-preview only applies"), 1u);
        EXPECT_EQ(elsewhere->IssuesMentioning("-be-dim-color applies"), 1u);
        EXPECT_FALSE(elsewhere->Has("g", "dimColor"));

        const auto layer = Compile(R"(<div id="w" data-widget="windows" data-dim-time="soon" data-preview="nope"><div>no id</div></div>)");
        EXPECT_EQ(layer->IssuesMentioning("is not a number of seconds"), 1u);
        EXPECT_EQ(layer->IssuesMentioning("names no window"), 1u);
        EXPECT_EQ(layer->IssuesMentioning("needs an id"), 1u);
        EXPECT_FALSE(layer->Has("w", "dimFade"));
    }

    // ---- toggle, slider and progress bar ------------------------------------------------------------------------------------------

    TEST_F(UIWebTest, TheSettingsPanelInHtmlAndCssBuildsTheElementsOfTheXml) {
        const auto compiled = Compile(kSettingsHtml, kSettingsCss);
        ASSERT_FALSE(compiled->deserializeErrors) << compiled->xml.c_str();
        EXPECT_FALSE(compiled->report.HasIssues()) << compiled->report.issues[0].message.c_str() << " / " << compiled->xml.c_str();

        pugi::xml_document reference;
        ASSERT_TRUE(reference.load_string(SettingsPanelXml().c_str()));
        ExpectSameAttributes(reference.child("ui").child("elements").child("element"), compiled->document.child("ui").child("elements").child("element"));

        const UIScreenContent expected = ReadXml(SettingsPanelXml());
        ExpectSameElementsAsCompiled(expected.elements, compiled->content.elements);
        EXPECT_TRUE(expected.variants == compiled->content.variants) << compiled->xml.c_str();
        EXPECT_EQ(compiled->report.variants, 1u);

        const auto* sound = Require(compiled->Element("Sound")).GetComponent<UIToggleComponent>();
        ASSERT_NE(sound, nullptr) << "a data-widget=\"toggle\" div is a row with a UIToggleComponent";
        EXPECT_EQ(sound->bind.ToStringView(), "soundOn");
        EXPECT_EQ(sound->action.ToStringView(), "SettingsSound");
        EXPECT_EQ(sound->onValue.ToStringView(), "true") << "data-on and data-off were not written, so the defaults stand";
        EXPECT_EQ(sound->offValue.ToStringView(), "false");
        EXPECT_EQ(Require(Require(compiled->Element("SoundCaption")).GetComponent<UITextComponent>()).text, "{#settings.sound}") << "the caption of a toggle is its text";
        EXPECT_NE(Require(compiled->Element("SoundSwitch")).GetComponent<UISwitchComponent>(), nullptr);
        EXPECT_TRUE(Require(compiled->Element("Sound")).IsInteractive());
        const auto* volume = Require(compiled->Element("Volume")).GetComponent<UISliderComponent>();
        ASSERT_NE(volume, nullptr) << "a data-widget=\"slider\" div is an element with a UISliderComponent";
        EXPECT_FALSE(Require(Require(compiled->Element("Volume")).GetComponent<UIInputClicker>()).stateLook) << "the plate of a slider stays still";
        EXPECT_EQ(volume->bind.ToStringView(), "volume");
        EXPECT_EQ(volume->action.ToStringView(), "SettingsVolume");
        EXPECT_FLOAT_EQ(volume->minValue, 0.0f);
        EXPECT_FLOAT_EQ(volume->maxValue, 1.0f);
        EXPECT_FLOAT_EQ(volume->step, 0.1f);
        const auto* progress = Require(compiled->Element("Progress")).Cast<UIProgressBar>();
        ASSERT_NE(progress, nullptr) << "a data-widget=\"progress\" div is a UIProgressBar";
        EXPECT_EQ(progress->bind.ToStringView(), "progress");
        EXPECT_FLOAT_EQ(progress->maxValue, 100.0f);
        EXPECT_FALSE(progress->interactive);
        EXPECT_FALSE(progress->blocksInput) << "a progress bar takes no input";
    }

    TEST_F(UIWebTest, TheSettingsPanelInHtmlLaysOutLikeTheXmlInLandscapeAndPortrait) {
        const auto compiled = Compile(kSettingsHtml, kSettingsCss);
        ASSERT_FALSE(compiled->deserializeErrors) << compiled->xml.c_str();
        const UIScreenContent expectedContent = ReadXml(SettingsPanelXml());
        // A landscape view of a square play area (the portrait variant is off) and a portrait view (the variant is on)
        for (const auto& [viewWidth, viewHeight] : {Pair<float, float>{840.0f, 800.0f}, {560.0f, 840.0f}}) {
            LaidOut web(compiled->content);
            LaidOut xml(expectedContent);
            web.InSceneView(viewWidth, viewHeight);
            xml.InSceneView(viewWidth, viewHeight);
            for (const auto& [width, height] : {Pair<float, float>{1280.0f, 720.0f}, {640.0f, 360.0f}, {720.0f, 1280.0f}, {480.0f, 480.0f}, {2560.0f, 1080.0f}}) {
                web.At(width, height);
                xml.At(width, height);
                for (const char* name : kSettingsPlateNames) {
                    SCOPED_TRACE(Format("{} in a {}x{} view at {}x{}", name, viewWidth, viewHeight, width, height).c_str());
                    ExpectSameRect(xml.Find(name), web.Find(name), name);
                }
            }
        }
        // The portrait variant really changed the shape, and the three widgets have a rect (a slider of height 56, a bar of 24)
        const struct {
            float viewWidth;
            float viewHeight;
            float plateHeight;
        } shapes[] = {{840.0f, 800.0f, 416.0f}, {560.0f, 840.0f, 456.0f}};
        for (const auto& shape : shapes) {
            LaidOut web(compiled->content);
            web.InSceneView(shape.viewWidth, shape.viewHeight);
            web.At(1280.0f, 720.0f);
            EXPECT_FLOAT_EQ(Require(web.Find("Plate")).rect.h, shape.plateHeight) << shape.viewWidth;
            EXPECT_FLOAT_EQ(Require(web.Find("Volume")).rect.h, 56.0f);
            EXPECT_GT(Require(web.Find("Volume")).rect.w, 100.0f);
            EXPECT_FLOAT_EQ(Require(web.Find("Progress")).rect.h, 24.0f);
            EXPECT_FLOAT_EQ(Require(web.Find("Sound")).rect.h, 56.0f);
        }
    }

    TEST_F(UIWebTest, TheSettingsPanelInHtmlFollowsTheVariablesAndTheStrings) {
        const auto compiled = Compile(kSettingsHtml, kSettingsCss);
        UIStrings& strings = CoreManager::GetUIStrings();
        strings.Set("en"_intern, "settings.sound", "Sound");
        strings.Set("de"_intern, "settings.sound", "Geraeuscheffekte");
        auto* sound = Require(compiled->Element("Sound")).GetComponent<UIToggleComponent>();
        auto* caption = Require(compiled->Element("SoundCaption")).GetComponent<UITextComponent>();
        auto* volume = Require(compiled->Element("Volume")).GetComponent<UISliderComponent>();
        auto* progress = Require(compiled->Element("Progress")).Cast<UIProgressBar>();
        ASSERT_TRUE(sound != nullptr && caption != nullptr && volume != nullptr && progress != nullptr);

        EXPECT_FALSE(sound->IsOn());
        EXPECT_FLOAT_EQ(progress->GetFraction(), 0.0f);
        CoreManager::GetUIVars().Set("soundOn"_intern, "true");
        CoreManager::GetUIVars().Set("volume"_intern, "0.5");
        CoreManager::GetUIVars().Set("progress"_intern, 25);
        EXPECT_TRUE(sound->IsOn());
        EXPECT_FLOAT_EQ(volume->GetValue(), 0.5f);
        EXPECT_FLOAT_EQ(volume->GetFraction(), 0.5f);
        EXPECT_FLOAT_EQ(progress->GetFraction(), 0.25f);

        EXPECT_EQ(caption->GetDisplayText(), "Sound");
        strings.SetLanguage("de"_intern);
        EXPECT_EQ(caption->GetDisplayText(), "Geraeuscheffekte") << "a {#key} caption of a toggle follows the language";
    }

    TEST_F(UIWebTest, TheWidgetsTakeTheirAttributesAndColors) {
        const auto compiled = Compile(R"(
<div id="t" data-widget="Toggle" data-bind="muted" action="Mute" data-on="1" data-off="0" disabled>Mute</div>
<div id="s" data-widget="slider" data-bind="v" data-action="Set" data-min="-5" data-max="5.5" data-step="0.5" disabled></div>
<div id="p" data-widget="progress" data-bind="load" data-max="200"></div>
<div id="d" data-widget="slider"></div>)",
                                      R"(
#t, #s, #p { -be-track-color: #20202080; -be-fill-color: rgb(10, 200, 30); }
#t, #s { -be-thumb-color: #ffeeddff; }
#t { background: rgb(1, 2, 3); }
#p { background: rgb(4, 5, 6); height: 24px; }
)");
        ASSERT_FALSE(compiled->deserializeErrors) << compiled->xml.c_str();
        EXPECT_TRUE(compiled->report.issues.empty()) << compiled->report.issues[0].message.c_str();

        EXPECT_FALSE(compiled->Component("t", "UIToggleComponent").empty()) << "the widget name is not case sensitive";
        EXPECT_EQ(compiled->Find("t").attribute("type").as_string(), String("UIElement"));
        EXPECT_EQ(compiled->ComponentAttr("t", "UIToggleComponent", "bind"), "muted");
        EXPECT_EQ(compiled->ComponentAttr("t", "UIToggleComponent", "action"), "Mute") << "the plain `action` attribute is accepted as on a button";
        EXPECT_EQ(compiled->ComponentAttr("t", "UIToggleComponent", "onValue"), "1");
        EXPECT_EQ(compiled->ComponentAttr("t", "UIToggleComponent", "offValue"), "0");
        EXPECT_EQ(compiled->ComponentAttr("t", "UIInputClicker", "disabled"), "true");
        EXPECT_EQ(compiled->ComponentAttr("tCaption", "UITextComponent", "text"), "Mute");
        EXPECT_EQ(compiled->Attr("t", "color"), "1,2,3,255") << "the background is the fill behind the caption";
        EXPECT_EQ(compiled->ComponentAttr("tSwitch", "UISwitchComponent", "trackColor"), "32,32,32,128");
        EXPECT_EQ(compiled->ComponentAttr("tSwitch", "UISwitchComponent", "fillColor"), "10,200,30,255");
        EXPECT_EQ(compiled->ComponentAttr("tSwitch", "UISwitchComponent", "thumbColor"), "255,238,221,255");
        for (const char* moved : {"bind", "action", "onValue", "offValue", "disabled", "text", "trackColor", "fillColor", "thumbColor"}) {
            EXPECT_FALSE(compiled->Has("t", moved)) << moved << " lives on a component";
        }
        EXPECT_FALSE(compiled->Has("t", "blocksInput")) << "a toggle takes input by itself, whatever its background";

        EXPECT_EQ(compiled->ComponentAttr("s", "UISliderComponent", "bind"), "v");
        EXPECT_EQ(compiled->ComponentAttr("s", "UISliderComponent", "action"), "Set");
        EXPECT_EQ(compiled->ComponentAttr("s", "UISliderComponent", "minValue"), "-5");
        EXPECT_EQ(compiled->ComponentAttr("s", "UISliderComponent", "maxValue"), "5.5");
        EXPECT_EQ(compiled->ComponentAttr("s", "UISliderComponent", "step"), "0.5");
        EXPECT_EQ(compiled->ComponentAttr("s", "UIInputClicker", "disabled"), "true");
        EXPECT_EQ(compiled->ComponentAttr("s", "UIInputClicker", "stateLook"), "false");
        EXPECT_EQ(compiled->ComponentAttr("s", "UISliderComponent", "thumbColor"), "255,238,221,255");
        EXPECT_EQ(compiled->ComponentAttr("s", "UISliderComponent", "fillColor"), "10,200,30,255");

        EXPECT_EQ(compiled->Attr("p", "maxValue"), "200");
        EXPECT_FALSE(compiled->Has("p", "minValue"));
        EXPECT_EQ(compiled->Attr("p", "color"), "4,5,6,255");
        EXPECT_EQ(compiled->Attr("p", "trackColor"), "32,32,32,128");
        EXPECT_FALSE(compiled->Has("p", "thumbColor"));
        EXPECT_FALSE(compiled->Has("p", "blocksInput")) << "a progress bar never takes input, a background or not";

        EXPECT_FALSE(compiled->Component("d", "UISliderComponent").attribute("minValue")) << "nothing written, nothing invented";
        EXPECT_FALSE(compiled->Component("d", "UISliderComponent").attribute("step"));

        const auto* toggle = Require(compiled->Element("t")).GetComponent<UIToggleComponent>();
        const auto* look = Require(compiled->Element("tSwitch")).GetComponent<UISwitchComponent>();
        const auto* slider = Require(compiled->Element("s")).GetComponent<UISliderComponent>();
        ASSERT_TRUE(toggle != nullptr && look != nullptr && slider != nullptr);
        EXPECT_TRUE(Require(compiled->Element("t")).IsDisabled());
        EXPECT_EQ(toggle->onValue.ToStringView(), "1");
        EXPECT_EQ(look->fillColor.g, 200);
        EXPECT_FLOAT_EQ(slider->minValue, -5.0f);
        EXPECT_FLOAT_EQ(slider->step, 0.5f);
        EXPECT_TRUE(Require(compiled->Element("s")).IsDisabled());
    }

    TEST_F(UIWebTest, NumbersOfTheWidgetsAreWrittenAsNumbers) {
        const auto compiled = Compile(R"(<div id="s" data-widget="slider" data-min=" 0.0 " data-max="1e2" data-step="1.50"></div>)");
        EXPECT_EQ(compiled->ComponentAttr("s", "UISliderComponent", "minValue"), "0");
        EXPECT_EQ(compiled->ComponentAttr("s", "UISliderComponent", "maxValue"), "100");
        EXPECT_EQ(compiled->ComponentAttr("s", "UISliderComponent", "step"), "1.5");
        EXPECT_TRUE(compiled->report.issues.empty());
    }

    TEST_F(UIWebTest, WidgetMisuseIsReported) {
        const auto stray = Compile(R"(<div id="a" data-step="1" data-min="0" data-max="1" data-on="x" data-off="y" data-action="Go" data-bind="v"></div>)");
        EXPECT_EQ(stray->IssuesMentioning("data-step only applies"), 1u);
        EXPECT_EQ(stray->IssuesMentioning("data-min only applies"), 1u);
        EXPECT_EQ(stray->IssuesMentioning("data-max only applies"), 1u);
        EXPECT_EQ(stray->IssuesMentioning("data-on only applies"), 1u);
        EXPECT_EQ(stray->IssuesMentioning("data-off only applies"), 1u);
        EXPECT_EQ(stray->IssuesMentioning("data-action only applies"), 1u);
        EXPECT_EQ(stray->IssuesMentioning("data-bind only applies"), 1u);
        for (const char* key : {"step", "minValue", "maxValue", "onValue", "offValue", "action", "bind"}) {
            EXPECT_FALSE(stray->Has("a", key)) << key << " has no widget to read it, so nothing is written";
        }

        const auto wrong = Compile(R"(<div id="p" data-widget="progress" data-step="1" data-action="Go"></div><div id="s" data-widget="slider" data-on="1"></div>)");
        EXPECT_EQ(wrong->IssuesMentioning("data-step only applies"), 1u);
        EXPECT_EQ(wrong->IssuesMentioning("data-action only applies"), 1u);
        EXPECT_EQ(wrong->IssuesMentioning("data-on only applies"), 1u);
        EXPECT_FALSE(wrong->Has("p", "step"));
        EXPECT_FALSE(wrong->Has("p", "action"));
        EXPECT_FALSE(wrong->Has("s", "onValue"));

        const auto bad = Compile(R"(<div id="s" data-widget="slider" data-min="low" data-max="inf" data-step="-1"></div><div id="p" data-widget="progress" data-max="ten"></div>)");
        EXPECT_EQ(bad->IssuesMentioning("data-min=\"low\" is not a number"), 1u);
        EXPECT_EQ(bad->IssuesMentioning("data-max=\"inf\" is not a number"), 1u);
        EXPECT_EQ(bad->IssuesMentioning("data-max=\"ten\" is not a number"), 1u);
        EXPECT_EQ(bad->IssuesMentioning("data-step=\"-1\" is not a number of 0 or more"), 1u);
        for (const char* key : {"minValue", "maxValue", "step"}) {
            EXPECT_FALSE(bad->Has("s", key)) << key;
        }
        EXPECT_FALSE(bad->Has("p", "maxValue"));

        const auto onButton = Compile(R"(<button id="b" data-widget="toggle">B</button><img id="i" src="x" data-widget="slider"><div id="p" data-widget="progress" disabled></div>)");
        EXPECT_EQ(onButton->IssuesMentioning("data-widget=\"toggle\" on a <button> is left out"), 1u);
        EXPECT_EQ(onButton->IssuesMentioning("data-widget=\"slider\" on a <img> is left out"), 1u);
        EXPECT_EQ(onButton->IssuesMentioning("disabled does not apply to a progress bar"), 1u);
        EXPECT_EQ(onButton->Find("b").attribute("type").as_string(), String("UIElement")) << "a button that is no segment is composed";
        EXPECT_EQ(onButton->Find("i").attribute("type").as_string(), String("UIElement")) << "an image is an element with a UIImageComponent";
        EXPECT_FALSE(onButton->Component("i", "UIImageComponent").empty());
        EXPECT_FALSE(onButton->Has("p", "disabled"));

        const auto inside = Compile(R"(<div id="s" data-widget="slider"><span id="x">hi</span></div>)");
        EXPECT_EQ(inside->IssuesMentioning("shows no content"), 1u);
        EXPECT_TRUE(inside->Find("x").empty()) << "its children are not elements";
    }

    TEST_F(UIWebTest, WidgetColorsOnAnythingElseAreReported) {
        const auto compiled = Compile(R"(<div id="d"></div><button id="b">B</button><span id="l">L</span><div id="p" data-widget="progress"></div>)",
                                      "#d, #b, #l { -be-fill-color: red; -be-track-color: red; } #p { -be-thumb-color: red; } #d { -be-thumb-color: red; }");
        EXPECT_EQ(compiled->IssuesMentioning("-be-fill-color applies to a toggle, slider or progress bar only"), 3u) << "one for each tag it stands on";
        EXPECT_EQ(compiled->IssuesMentioning("-be-track-color applies to a toggle, slider or progress bar only"), 3u) << "one for each tag it stands on";
        EXPECT_EQ(compiled->IssuesMentioning("-be-thumb-color applies to a toggle, slider or scroll view only"), 1u) << "a progress bar has no thumb";
        for (const char* name : {"d", "b", "l", "p"}) {
            EXPECT_FALSE(compiled->Has(name, "fillColor")) << name;
            EXPECT_FALSE(compiled->Has(name, "trackColor")) << name;
            EXPECT_FALSE(compiled->Has(name, "thumbColor")) << name;
        }
        const auto bad = Compile(R"(<div id="t" data-widget="toggle">T</div>)", "#t { -be-fill-color: notacolor; }");
        EXPECT_EQ(bad->IssuesMentioning("'-be-fill-color: notacolor' is not understood"), 1u);
        EXPECT_EQ(bad->report.declarationsUnsupported, 1u);
        EXPECT_FALSE(bad->Has("t", "fillColor"));
    }

    TEST_F(UIWebTest, AStateRuleOnAWidgetIsReportedAndNotApplied) {
        const auto compiled =
            Compile(R"(<div id="t" data-widget="toggle">T</div><div id="s" data-widget="slider"></div><div id="p" data-widget="progress"></div>)",
                    "div { background: #101010 } #s:hover { background: #202020 } #t:active { background: #303030 } #p:disabled { -be-fill-color: red } #t:checked { background: #404040 }");
        EXPECT_EQ(compiled->IssuesMentioning("a state rule does not apply to a toggle, slider or progress bar"), 2u) << "one message per property and tag, however many elements";
        EXPECT_EQ(compiled->IssuesMentioning("('color' of a <div> is left out)"), 1u);
        EXPECT_EQ(compiled->IssuesMentioning("('fillColor' of a <div> is left out)"), 1u);
        EXPECT_EQ(compiled->Attr("t", "color"), "16,16,16,255") << "the base look is kept";
        EXPECT_EQ(compiled->Attr("s", "color"), "16,16,16,255");
        for (const char* name : {"t", "s", "p"}) {
            EXPECT_FALSE(compiled->Has(name, "hoverColor")) << name;
            EXPECT_FALSE(compiled->Has(name, "pressedColor")) << name;
            EXPECT_FALSE(compiled->Has(name, "selectedColor")) << name;
            EXPECT_FALSE(compiled->Has(name, "disabledColor")) << name;
        }
        EXPECT_EQ(compiled->Attr("p", "fillColor"), "") << "the rule did not change the base look";
    }

    TEST_F(UIWebTest, PointerEventsOnAWidgetIsReported) {
        const auto compiled = Compile(R"(<div id="s" data-widget="slider"></div>)", "#s { pointer-events: none }");
        EXPECT_EQ(compiled->IssuesMentioning("pointer-events does not apply to a toggle, slider or progress bar"), 1u);
        EXPECT_FALSE(compiled->Has("s", "blocksInput"));
    }

    TEST_F(UIWebTest, AWidgetKeepsItsCounters) {
        const auto compiled =
            Compile(R"(<div id="t" data-widget="toggle" data-bind="a">T</div><div id="s" data-widget="slider" data-bind="b"></div><div id="p" data-widget="progress" data-bind="c"></div>)",
                    "div { height: 56px; -be-fill-color: #00ff00 }");
        EXPECT_EQ(compiled->report.elements, 5u) << "the toggle is a row and two children, the slider and the bar one element each";
        EXPECT_EQ(compiled->report.rules, 1u);
        EXPECT_EQ(compiled->report.declarations, 2u);
        EXPECT_EQ(compiled->report.declarationsUnsupported, 0u);
        EXPECT_TRUE(compiled->report.issues.empty());
    }

    TEST_F(UIWebTest, AToggleCaptionKeepsItsStringReferenceAndVariables) {
        const auto compiled = Compile(R"(<div id="t" data-widget="toggle" data-bind="a">{#settings.sound}: <b>{state}</b></div>)");
        EXPECT_EQ(compiled->ComponentAttr("tCaption", "UITextComponent", "text"), "{#settings.sound}: {state}") << "inline elements are part of the caption";
        EXPECT_TRUE(compiled->report.issues.empty());
    }

    // ---- the text field ------------------------------------------------------------------------------------------------------

    TEST_F(UIWebTest, AnInputCompilesToTheFieldWrittenByHand) {
        const auto compiled = Compile(R"(<div id="form"><input id="Name" data-bind="name" data-action="Join" placeholder="{#join.name} &amp; code" maxlength="12"
data-filter="Latin-Digits" data-allowed="_-" disabled></div>)",
                                      R"(
#form { width: 320px; height: 64px; color: #010203; font-weight: bold; font-family: ui/Mono.ttf; }
input { width: 100%; height: 48px; font-size: 24px; background: #202030; border-radius: 8px; border: 1px solid #ffffff;
        caret-color: #ff0000; -be-placeholder-color: #00ff0080; -be-selection-color: var(--accent); -be-focus-color: #0000ff; }
input:hover { background: #303040 }
input:active { background: #101020 }
input:disabled { background: #404040 }
@media (orientation: portrait) { input { font-size: 32px } }
)");
        ASSERT_FALSE(compiled->deserializeErrors) << compiled->xml.c_str();
        EXPECT_TRUE(compiled->report.issues.empty()) << compiled->report.issues[0].message.c_str();

        constexpr const char* kByHand = R"(<element type="UIElement" name="Name" width="100%" height="48" fontSize="24" color="32,32,48,255" cornerRadius="8" borderWidth="1"
  borderColor="255,255,255,255" hoverColor="48,48,64,255" pressedColor="16,16,32,255" disabledColor="64,64,64,255">
  <components>
    <component type="UIInputClicker" disabled="true"/>
    <component type="UITextFieldComponent" bind="name" action="Join" placeholder="{#join.name} &amp; code" maxLength="12" filter="LatinDigits" allowed="_-" font="ui/Mono.ttf"
      fontWeight="700" textColor="1,2,3,255" placeholderColor="0,255,0,128" selectionColor="@accent" caretColor="255,0,0,255" focusColor="0,0,255,255"/>
  </components>
</element>)";
        pugi::xml_document reference;
        ASSERT_TRUE(reference.load_string(kByHand));
        ExpectSameAttributes(reference.child("element"), compiled->Find("Name"));
        EXPECT_NE(compiled->xml.find("element=\"Name\" fontSize=\"32\""), String::npos) << "the font size of a field is its element's";

        const auto* field = Require(compiled->Element("Name")).GetComponent<UITextFieldComponent>();
        ASSERT_NE(field, nullptr);
        EXPECT_EQ(field->maxLength, 12u);
        EXPECT_EQ(field->filter, UITextFilter::LatinDigits);
        EXPECT_TRUE(Require(compiled->Element("Name")).IsDisabled());
        EXPECT_TRUE(Require(compiled->Element("Name")).IsInteractive());
    }

    TEST_F(UIWebTest, AnInputWithNothingSaidWritesNothingMore) {
        const auto compiled = Compile(R"(<input id="a"><input id="b" type="TEXT" action="Go">)", "input { background: #202020; display: block }");
        EXPECT_TRUE(compiled->report.issues.empty()) << compiled->report.issues[0].message.c_str();
        constexpr const char* kByHand = R"(<elements>
  <element type="UIElement" name="a" color="32,32,32,255"><components><component type="UIInputClicker"/><component type="UITextFieldComponent"/></components></element>
  <element type="UIElement" name="b" color="32,32,32,255"><components><component type="UIInputClicker"/><component type="UITextFieldComponent" action="Go"/></components></element>
</elements>)";
        pugi::xml_document reference;
        ASSERT_TRUE(reference.load_string(kByHand));
        pugi::xml_node actual = compiled->document.child("ui").child("elements").first_child();
        for (pugi::xml_node expected : reference.child("elements").children()) {
            ASSERT_TRUE(actual);
            ExpectSameAttributes(expected, actual);
            actual = actual.next_sibling();
        }
        EXPECT_FALSE(actual);
        EXPECT_EQ(compiled->report.elements, 2u);
    }

    TEST_F(UIWebTest, WhatAnInputCannotDoIsReported) {
        const auto compiled = Compile(R"(<input id="n" type="number" value="7" readonly pattern="x" maxlength="0" data-filter="hex" title="T" data-value="v" data-widget="slider">
<input id="f" maxlength="1.5"><input id="g" maxlength="100000">)");
        for (const char* message :
             {"<input type=\"number\"> is not supported", "value is not supported on an <input>", "readonly is not supported on an <input>", "pattern is not supported on an <input>",
              "maxlength=\"0\" is not a whole number", "maxlength=\"1.5\" is not a whole number", "maxlength=\"100000\" is not a whole number", "data-filter=\"hex\" is not supported",
              "title only applies to a <button>", "data-value only applies to a <button>", "data-widget=\"slider\" on a <input> is left out"}) {
            EXPECT_EQ(compiled->IssuesMentioning(message), 1u) << message;
        }
        EXPECT_FALSE(compiled->Component("n", "UITextFieldComponent").empty()) << "an unsupported type is still read as a text field";
        for (const char* name : {"n", "f", "g"}) {
            EXPECT_FALSE(compiled->HasComponentAttr(name, "UITextFieldComponent", "maxLength")) << name;
        }
        EXPECT_FALSE(compiled->HasComponentAttr("n", "UITextFieldComponent", "filter"));

        const auto stray = Compile(R"(<div id="d" placeholder="p" maxlength="3" data-filter="digits" data-allowed="a"></div>)");
        for (const char* message :
             {"placeholder only applies to an <input>", "maxlength only applies to an <input>", "data-filter only applies to an <input>", "data-allowed only applies to an <input>"}) {
            EXPECT_EQ(stray->IssuesMentioning(message), 1u) << message;
        }
        EXPECT_TRUE(stray->Find("d").child("components").empty());
    }

    TEST_F(UIWebTest, StylesAnInputCannotShowAndFieldColorsElsewhereAreReported) {
        const auto compiled = Compile(R"(<div id="d"></div><input id="n">)", "#d { caret-color: red; -be-placeholder-color: red; -be-selection-color: red; -be-focus-color: red; }"
                                                                             "#n { text-align: center; text-shadow: 1px 1px black; text-overflow: ellipsis; pointer-events: none; -be-fill-color: red }"
                                                                             "#n:focus { background: red } #n:checked { background: blue } #n:hover { color: green }");
        for (const char* message :
             {"caret-color applies to an <input> only", "-be-placeholder-color applies to an <input> only", "-be-selection-color applies to an <input> only",
              "-be-focus-color applies to an <input> only", "text-align and vertical-align do not apply to an <input>", "text-shadow and -be-text-outline do not apply to an <input>",
              "text-overflow, -be-text-fit and -be-min-font-size do not apply", "pointer-events does not apply to an <input>", "-be-fill-color applies to a toggle, slider or progress bar only",
              "':focus'", "not 'color' of a <input>", "not 'textColor' of a <input>"}) {
            EXPECT_EQ(compiled->IssuesMentioning(message), 1u) << message;
        }
        EXPECT_TRUE(compiled->Find("d").child("components").empty());
        for (const char* key : {"textShadow", "align", "overflow"}) {
            EXPECT_FALSE(compiled->HasComponentAttr("n", "UITextFieldComponent", key)) << key;
        }
        EXPECT_FALSE(compiled->Has("n", "selectedColor"));
        EXPECT_FALSE(compiled->Has("n", "blocksInput"));
    }

    // ---- the chart -----------------------------------------------------------------------------------------------------------

    TEST_F(UIWebTest, AChartCompilesToTheChartWrittenByHand) {
        const auto compiled = Compile(R"(<div id="Census" data-widget="chart" data-x-min="-1.5" data-x-max="1700000000.25" data-y-min="0" data-y-max="1e3" data-x-title="{#census.days}"
data-y-title="Animals" data-legend="false" data-axes="false" data-grid="true" data-readout="false" data-zoom="Both" data-heatmap="pairs" data-value-min="2" data-value-max="40">
  <div id="foxes" data-series="foxes" data-label="Foxes" data-mode="Points" data-width="3"></div>
  <div data-series="rabbits" data-mode="both" data-width="0"></div>
  <span data-series="owls"></span>
</div>)",
                                      R"(
#Census { width: 400px; height: 200px; font-size: 18px; color: #010203; background: #202030;
          -be-axis-color: var(--accent); -be-grid-color: #04050680; -be-low-color: #070809; -be-high-color: var(--panel); }
#foxes { background: #ff0000; }
#Census > span { background: var(--accent); }
@media (orientation: portrait) { #Census { height: 320px; font-size: 24px } }
)");
        ASSERT_FALSE(compiled->deserializeErrors) << compiled->xml.c_str();
        EXPECT_TRUE(compiled->report.issues.empty()) << compiled->report.issues[0].message.c_str();
        EXPECT_EQ(compiled->report.elements, 1u) << "a series is no element";

        constexpr const char* kByHand = R"(<element type="UIElement" name="Census" width="400" height="200" fontSize="18" color="32,32,48,255" blocksInput="true">
  <components>
    <component type="UIChartComponent" xMin="-1.5" xMax="1700000000.25" yMin="0" yMax="1000" axes="false" grid="true" axisColor="@accent" gridColor="4,5,6,128" xTitle="{#census.days}"
      yTitle="Animals" legend="false" textColor="1,2,3,255" readout="false" zoom="Both" heatmap="pairs" lowColor="7,8,9,255" highColor="@panel" valueMin="2" valueMax="40">
      <series>
        <item data="foxes" label="Foxes" color="255,0,0,255" mode="Points" width="3"/>
        <item data="rabbits" mode="Both" width="0"/>
        <item data="owls" color="@accent"/>
      </series>
    </component>
  </components>
</element>)";
        pugi::xml_document reference;
        ASSERT_TRUE(reference.load_string(kByHand));
        ExpectSameAttributes(reference.child("element"), compiled->Find("Census"));
        const UIScreenContent byHand = ReadXml(Format("<ui><elements>{}</elements></ui>", kByHand));
        ASSERT_EQ(byHand.elements.size(), 1u);
        const auto* expected = byHand.elements[0]->GetComponent<UIChartComponent>();
        const auto* chart = Require(compiled->Element("Census")).GetComponent<UIChartComponent>();
        ASSERT_NE(expected, nullptr);
        ASSERT_NE(chart, nullptr);
        EXPECT_TRUE(chart->series == expected->series);
        EXPECT_EQ(chart->xMax, Optional<double>(1700000000.25)) << "an end of an axis keeps the precision of a double";
        EXPECT_NE(compiled->xml.find("element=\"Census\" height=\"320\" fontSize=\"24\""), String::npos) << compiled->xml.c_str();
    }

    TEST_F(UIWebTest, AChartWithNothingSaidWritesNothingMore) {
        const auto compiled = Compile(R"(<div id="a" data-widget="Chart"><div data-series="n"></div></div><div id="b" data-widget="chart"></div>)");
        EXPECT_TRUE(compiled->report.issues.empty()) << compiled->report.issues[0].message.c_str();
        constexpr const char* kByHand = R"(<elements>
  <element type="UIElement" name="a"><components><component type="UIChartComponent"/></components></element>
  <element type="UIElement" name="b"><components><component type="UIChartComponent"/></components></element>
</elements>)";
        pugi::xml_document reference;
        ASSERT_TRUE(reference.load_string(kByHand));
        pugi::xml_node actual = compiled->document.child("ui").child("elements").first_child();
        for (pugi::xml_node expected : reference.child("elements").children()) {
            ASSERT_TRUE(actual);
            ExpectSameAttributes(expected, actual);
            actual = actual.next_sibling();
        }
        EXPECT_FALSE(actual);
        const pugi::xml_node series = compiled->Component("a", "UIChartComponent").child("series");
        EXPECT_EQ(String(series.first_child().attribute("data").as_string()), "n");
        EXPECT_FALSE(series.first_child().attribute("color")) << "no background of its own: the palette";
        EXPECT_FALSE(compiled->Component("b", "UIChartComponent").child("series"));
    }

    TEST_F(UIWebTest, PointerEventsNoneTurnsTheReadoutOfAChartOff) {
        const auto compiled =
            Compile(R"(<div id="c" data-widget="chart"></div><div id="p" data-widget="chart"></div>)", "#c { pointer-events: none } #p { pointer-events: none; background: #101010; color: white }");
        EXPECT_TRUE(compiled->report.issues.empty()) << compiled->report.issues[0].message.c_str();
        for (const char* name : {"c", "p"}) {
            EXPECT_EQ(compiled->ComponentAttr(name, "UIChartComponent", "readout"), "false") << name;
            EXPECT_FALSE(compiled->Has(name, "blocksInput")) << name;
            const auto* chart = Require(compiled->Element(name)).GetComponent<UIChartComponent>();
            ASSERT_NE(chart, nullptr) << name;
            EXPECT_FALSE(chart->TakesPointer()) << name;
        }

        const auto against = Compile(R"(<div id="c" data-widget="chart" data-readout="true" data-zoom="x"></div>)", "#c { pointer-events: none }");
        EXPECT_EQ(against->IssuesMentioning("data-readout=\"true\" has no effect with pointer-events: none"), 1u);
        EXPECT_EQ(against->IssuesMentioning("does not keep the pointer off a chart with data-zoom"), 1u);
        EXPECT_EQ(against->ComponentAttr("c", "UIChartComponent", "readout"), "false");
    }

    TEST_F(UIWebTest, WhatAChartDoesNotUnderstandIsReported) {
        const auto compiled = Compile(R"(<div id="c" data-widget="chart" data-x-min="low" data-y-max="inf" data-value-min="" data-legend="no" data-grid data-readout="1" data-zoom="z"
data-heatmap="" data-bind="v" data-action="Go" data-value="1" disabled>
  loose text
  <span id="s">other</span>
  <div data-series=""></div>
  <div data-series="a" data-mode="bars" data-width="33" data-bind="v" data-badge="n" title="T" hidden>Foxes</div>
  <button data-series="b" data-width="-1"></button>
</div>)");
        for (const char* message : {"data-x-min=\"low\" is not a number",
                                    "data-y-max=\"inf\" is not a number",
                                    "data-value-min=\"\" is not a number",
                                    "data-legend=\"no\" is not \"true\" or \"false\"",
                                    "data-grid=\"\" is not \"true\" or \"false\"",
                                    "data-readout=\"1\" is not \"true\" or \"false\"",
                                    "data-zoom=\"z\" is not supported",
                                    "data-heatmap needs the name of a grid",
                                    "data-bind does not apply to data-widget=\"chart\"",
                                    "data-action only applies",
                                    "data-value only applies",
                                    "disabled does not apply to data-widget=\"chart\"",
                                    "text inside data-widget=\"chart\" is left out",
                                    "a <span> without data-series",
                                    "data-series needs the name of a series",
                                    "shows no content",
                                    "data-mode=\"bars\" is not supported",
                                    "data-width=\"33\" is not a number from 0 to 32",
                                    "data-width=\"-1\" is not a number from 0 to 32",
                                    "data-bind does not apply to a series",
                                    "title does not apply to a series",
                                    "data-badge on a <div> that makes no element",
                                    "cannot be hidden",
                                    "<button> is not supported, it is read as a <div>"}) {
            EXPECT_EQ(compiled->IssuesMentioning(message), 1u) << message;
        }
        EXPECT_TRUE(compiled->Find("s").empty());
        const pugi::xml_node chart = compiled->Component("c", "UIChartComponent");
        for (const char* key : {"xMin", "yMax", "valueMin", "legend", "grid", "readout", "zoom", "heatmap"}) {
            EXPECT_TRUE(chart.attribute(key).empty()) << key;
        }
        const pugi::xml_node first = chart.child("series").first_child();
        EXPECT_EQ(String(first.attribute("data").as_string()), "a");
        EXPECT_TRUE(first.attribute("mode").empty());
        EXPECT_TRUE(first.attribute("width").empty());
        EXPECT_EQ(String(first.next_sibling().attribute("data").as_string()), "b");
        EXPECT_FALSE(first.next_sibling().next_sibling()) << "a series with no name is left out";
    }

    TEST_F(UIWebTest, WhatBelongsToAChartIsReportedAnywhereElse) {
        const auto compiled = Compile(R"(<div id="d" data-x-min="0" data-x-max="1" data-y-min="0" data-y-max="1" data-x-title="x" data-y-title="y" data-legend="true" data-grid="true" data-axes="false"
data-readout="true" data-zoom="x" data-heatmap="h" data-value-min="0" data-value-max="1" data-series="s" data-label="l" data-mode="line" data-width="1"></div>)",
                                      "#d { -be-axis-color: red; -be-grid-color: red; -be-low-color: red; -be-high-color: red; }");
        for (const char* attribute : {"data-x-min", "data-x-max", "data-y-min", "data-y-max", "data-x-title", "data-y-title", "data-legend", "data-axes", "data-grid", "data-readout", "data-zoom",
                                      "data-heatmap", "data-value-min", "data-value-max"}) {
            EXPECT_EQ(compiled->IssuesMentioning(Format("{} only applies to an element with data-widget=\"chart\"", attribute).c_str()), 1u) << attribute;
        }
        for (const char* attribute : {"data-series", "data-label", "data-mode", "data-width"}) {
            EXPECT_EQ(compiled->IssuesMentioning(Format("{} only applies to a series", attribute).c_str()), 1u) << attribute;
        }
        for (const char* property : {"-be-axis-color", "-be-grid-color", "-be-low-color", "-be-high-color"}) {
            EXPECT_EQ(compiled->IssuesMentioning(Format("{} applies to an element with data-widget=\"chart\" only", property).c_str()), 1u) << property;
        }
        EXPECT_TRUE(compiled->Find("d").child("components").empty());
        for (const char* key : {"axisColor", "gridColor", "lowColor", "highColor"}) {
            EXPECT_FALSE(compiled->Has("d", key)) << key;
        }
    }

    TEST_F(UIWebTest, ASeriesTakesItsColorOnceAndOnlyAsItsBackground) {
        const auto compiled = Compile(R"(<div id="c" data-widget="chart"><div id="a" data-series="a"></div><div id="b" data-series="b"></div></div>)",
                                      R"(#c { overflow: auto; background-image: url(x) }
#a { -be-low-color: red; background: linear-gradient(red, blue) }
#b { background: transparent }
@media (orientation: portrait) { #b { background: red } }
#b:hover { background: blue })");
        for (const char* message : {"takes one colour as its background", "apply to the element with data-widget=\"chart\", not to its series", "overflow is left out",
                                    "background-image is not drawn by data-widget=\"chart\"", "@media changes 'series background 2'", "not 'series background 2' of a <div>"}) {
            EXPECT_EQ(compiled->IssuesMentioning(message), 1u) << message;
        }
        for (pugi::xml_node item : compiled->Component("c", "UIChartComponent").child("series").children()) {
            EXPECT_TRUE(item.attribute("color").empty()) << item.attribute("data").as_string();
        }
    }

    // ---- the cascade ---------------------------------------------------------------------------------------------------------

    TEST_F(UIWebTest, SpecificityBeatsOrderAndOrderBreaksTies) {
        const auto compiled = Compile(R"(<div id="a" class="c"></div><div id="b" class="c"></div>)", "#a { width: 10px } .c { width: 20px } div { width: 30px }\n"
                                                                                                     ".c { height: 1px } .c { height: 2px }\n");
        EXPECT_EQ(compiled->Attr("a", "width"), "10");
        EXPECT_EQ(compiled->Attr("b", "width"), "20");
        EXPECT_EQ(compiled->Attr("b", "height"), "2");
    }

    TEST_F(UIWebTest, NoNumberOfClassesBeatsAnId) {
        String classes;
        for (int i = 0; i < 300; ++i) {
            classes += ".a";
        }
        const auto compiled = Compile(R"(<div id="b" class="a"></div>)", Format("{0} {{ width: 1px }} #b {{ width: 2px; height: 2px }} {0} {{ height: 1px }}", classes));
        EXPECT_FALSE(compiled->report.HasIssues());
        EXPECT_EQ(compiled->Attr("b", "width"), "2");
        EXPECT_EQ(compiled->Attr("b", "height"), "2");
    }

    TEST_F(UIWebTest, ImportantBeatsSpecificityAndAStyleAttributeBeatsRules) {
        const auto compiled = Compile(R"(<div id="a" style="width: 5px; height: 6px"></div>)", "#a { width: 10px !important; height: 20px } div { width: 99px }");
        EXPECT_EQ(compiled->Attr("a", "width"), "10") << "!important in a rule beats the style attribute";
        EXPECT_EQ(compiled->Attr("a", "height"), "6") << "the style attribute beats an id";
    }

    TEST_F(UIWebTest, DescendantAndChildCombinators) {
        const auto compiled = Compile(R"(<div id="outer" class="o"><div id="mid"><span id="deep">x</span></div><span id="direct">y</span></div><span id="free">z</span>)",
                                      ".o span { width: 1px } .o > span { height: 2px }");
        EXPECT_EQ(compiled->Attr("deep", "width"), "1");
        EXPECT_EQ(compiled->Attr("direct", "width"), "1");
        EXPECT_FALSE(compiled->Has("free", "width"));
        EXPECT_FALSE(compiled->Has("deep", "height"));
        EXPECT_EQ(compiled->Attr("direct", "height"), "2");
    }

    TEST_F(UIWebTest, TextPropertiesAreInheritedAndAButtonKeepsItsOwnAlignment) {
        const auto compiled = Compile(R"(<div class="box"><span id="s">a</span><button id="b">b</button><div id="g"><span id="deep">c</span></div></div>)",
                                      ".box { color: #ff0000; font-size: 20px; text-align: right } #g { font-size: 30px }");
        EXPECT_EQ(compiled->ComponentAttr("s", "UITextComponent", "textColor"), "255,0,0,255");
        EXPECT_EQ(compiled->Attr("s", "fontSize"), "20");
        EXPECT_EQ(compiled->ComponentAttr("s", "UITextComponent", "align"), "Right");
        EXPECT_EQ(compiled->Attr("deep", "fontSize"), "30") << "a nearer declaration wins";
        EXPECT_EQ(compiled->Attr("b", "fontSize"), "20");
        EXPECT_EQ(compiled->ComponentAttr("b", "UITextComponent", "align"), "Center") << "text-align does not reach a button";
        EXPECT_FALSE(compiled->Has("g", "fontSize")) << "a group has no text to size";
    }

    // ---- what a property turns into ------------------------------------------------------------------------------------------

    TEST_F(UIWebTest, FlexBecomesAStack) {
        const auto compiled = Compile(R"(<div id="row"><span id="a">1</span><span id="b">2</span></div><div id="col"></div>)",
                                      "#row { display: flex; gap: 8px; padding: 4px 6px; flex-wrap: wrap; align-items: center }\n"
                                      "#col { display: flex; flex-direction: column }\n"
                                      "#a { flex: 1 1 0; } #b { flex-grow: 2 }");
        EXPECT_EQ(compiled->Attr("row", "layout"), "Stack");
        EXPECT_EQ(compiled->Attr("row", "direction"), "Horizontal") << "CSS lays out a flex container as a row";
        EXPECT_EQ(compiled->Attr("row", "spacing"), "8");
        EXPECT_EQ(compiled->Attr("row", "padding"), "6,4,6,4") << "top-bottom 4, left-right 6, written as left,top,right,bottom";
        EXPECT_EQ(compiled->Attr("row", "wrapChildren"), "true");
        EXPECT_EQ(compiled->Attr("row", "crossAlign"), "Center");
        EXPECT_FALSE(compiled->Has("col", "direction")) << "a column is the default of the stack";
        EXPECT_EQ(compiled->Attr("a", "flex"), "1");
        EXPECT_EQ(compiled->Attr("b", "flex"), "2");
        EXPECT_TRUE(compiled->report.issues.empty());
    }

    TEST_F(UIWebTest, PositionsBecomeAnAnchorAndAnOffset) {
        const auto compiled = Compile(R"(<div id="tl"></div><div id="br"></div><div id="fill"></div><div id="c"></div>)",
                                      "#tl { left: 10px; top: 20px } #br { right: 5px; bottom: 6px } #fill { inset: 8px 4px; margin: 1px }\n"
                                      "#c { anchor: center; left: 3px }");
        EXPECT_FALSE(compiled->Has("tl", "anchor"));
        EXPECT_EQ(compiled->Attr("tl", "x"), "10");
        EXPECT_EQ(compiled->Attr("tl", "y"), "20");
        EXPECT_EQ(compiled->Attr("br", "anchor"), "BottomRight");
        EXPECT_EQ(compiled->Attr("br", "x"), "-5");
        EXPECT_EQ(compiled->Attr("br", "y"), "-6");
        EXPECT_EQ(compiled->Attr("fill", "anchor"), "Stretch");
        EXPECT_EQ(compiled->Attr("fill", "margin"), "5,9,5,9") << "the inset plus the margin, as left,top,right,bottom";
        EXPECT_EQ(compiled->Attr("c", "anchor"), "Center");
        EXPECT_EQ(compiled->Attr("c", "x"), "3");
        EXPECT_TRUE(compiled->report.issues.empty());
    }

    TEST_F(UIWebTest, HiddenElements) {
        const auto compiled =
            Compile(R"(<div id="a" hidden></div><div id="b"></div><div id="c"></div><div id="d"></div>)", "#b { display: none } #c { visibility: hidden } #d { display: none } #d { display: block }");
        EXPECT_EQ(compiled->Attr("a", "visible"), "false");
        EXPECT_EQ(compiled->Attr("b", "visible"), "false");
        EXPECT_EQ(compiled->Attr("c", "visible"), "false");
        EXPECT_FALSE(compiled->Has("d", "visible"));
    }

    TEST_F(UIWebTest, ImagesAndPanelsWithASprite) {
        const auto compiled = Compile(R"(<img id="i" src="Hero"><img id="s" src="Hero"><div id="p"></div><div id="q"></div>)", "#s { object-fit: fill; aspect-ratio: 16 / 9 }\n"
                                                                                                                               "#p { background-image: url('Panel9'); border-image-slice: 12 8 }\n"
                                                                                                                               "#q { background: #112233 url(Plate) no-repeat }");
        ASSERT_FALSE(compiled->deserializeErrors) << compiled->xml.c_str();
        EXPECT_EQ(compiled->Find("i").attribute("type").as_string(), String("UIElement")) << "a picture is an element with a UIImageComponent";
        EXPECT_EQ(compiled->ComponentAttr("i", "UIImageComponent", "sprite"), "Hero");
        EXPECT_FALSE(compiled->Has("i", "sprite")) << "the sprite lives on the component";
        EXPECT_EQ(compiled->ComponentAttr("s", "UIImageComponent", "stretch"), "true");
        EXPECT_NEAR(StringUtils::ParseNumber<float>(compiled->Attr("s", "aspectRatio")).value_or(0.0f), 16.0f / 9.0f, 1e-4f);
        EXPECT_EQ(compiled->Find("p").attribute("type").as_string(), String("UIPanel"));
        EXPECT_EQ(compiled->Attr("p", "sprite"), "Panel9");
        EXPECT_EQ(compiled->Attr("p", "sliceBorder"), "8,12,8,12");
        EXPECT_FALSE(compiled->Has("p", "blocksInput")) << "a panel takes clicks by itself";
        EXPECT_EQ(compiled->Attr("q", "sprite"), "Plate");
        EXPECT_EQ(compiled->Attr("q", "color"), "17,34,51,255");
        EXPECT_TRUE(compiled->report.issues.empty());
    }

    TEST_F(UIWebTest, AnElementWithOnlyTextIsALabelAndItsBackgroundIsTheFill) {
        const auto compiled = Compile(R"(<div id="t" class="tag">  Hello,
            <b>big</b> world &amp; co<br>second line </div><p id="e"></p>)",
                                      ".tag { background: rgba(0, 0, 0, 0.5); white-space: nowrap; text-overflow: clip; line-height: 1.5; font-family: sans-serif }");
        ASSERT_FALSE(compiled->deserializeErrors) << compiled->xml.c_str();
        EXPECT_EQ(compiled->Find("t").attribute("type").as_string(), String("UIElement")) << "a text is an element with a UITextComponent";
        EXPECT_EQ(compiled->ComponentAttr("t", "UITextComponent", "text"), "Hello, big world & co\nsecond line");
        EXPECT_FALSE(compiled->Has("t", "text")) << "the text lives on the component";
        EXPECT_EQ(compiled->Attr("t", "color"), "0,0,0,128");
        EXPECT_EQ(compiled->Attr("t", "blocksInput"), "true") << "a visible plate takes clicks";
        EXPECT_EQ(compiled->ComponentAttr("t", "UITextComponent", "wrap"), "false");
        EXPECT_EQ(compiled->ComponentAttr("t", "UITextComponent", "overflow"), "Clip");
        EXPECT_EQ(compiled->ComponentAttr("t", "UITextComponent", "lineSpacing"), "1.5");
        EXPECT_TRUE(compiled->Component("t", "UITextComponent").attribute("font").empty()) << "a generic family is the default font";
        EXPECT_FALSE(compiled->Component("e", "UITextComponent").empty()) << "an empty <p> is a text that a variable can fill";
        EXPECT_TRUE(compiled->report.issues.empty());
    }

    TEST_F(UIWebTest, AHeadingTakesAFamilyAWeightAShadowAndAnOutline) {
        const auto compiled = Compile(R"(<h1 id="h">Title</h1>)", R"(h1 { font-family: "Russo One", sans-serif; font-weight: 700; text-shadow: 2px 2px #000000A0; -be-text-outline: 2px #000; })");
        ASSERT_FALSE(compiled->deserializeErrors) << compiled->xml.c_str();
        EXPECT_EQ(compiled->ComponentAttr("h", "UITextComponent", "fontFamily"), "Russo One");
        EXPECT_TRUE(compiled->Component("h", "UITextComponent").attribute("font").empty());
        EXPECT_EQ(compiled->ComponentAttr("h", "UITextComponent", "fontWeight"), "700");
        EXPECT_EQ(compiled->ComponentAttr("h", "UITextComponent", "textShadow"), "2,2,#000000A0");
        EXPECT_EQ(compiled->ComponentAttr("h", "UITextComponent", "textOutline"), "2,#000000FF");
        EXPECT_TRUE(compiled->report.issues.empty());

        auto* label = Require(compiled->Element("h")).GetComponent<UITextComponent>();
        ASSERT_NE(label, nullptr);
        EXPECT_EQ(label->fontFamily, "Russo One"_intern);
        EXPECT_EQ(label->fontWeight, 700);
        EXPECT_FLOAT_EQ(label->textEffects.outlineWidth, 2.0f);
        EXPECT_EQ(label->textEffects.shadowColor.a, 160);
    }

    TEST_F(UIWebTest, AButtonTakesThemTooAndAHoverThatLeavesThemAloneChangesColorsOnly) {
        const auto compiled =
            Compile(R"(<button id="b" data-action="Go">Go</button>)",
                    "button { background: #202020; font-weight: bold; font-family: Roboto; text-shadow: #000 0 1px; -be-text-outline: #FFF 1px } button:hover { background: #303030 }");
        ASSERT_FALSE(compiled->deserializeErrors) << compiled->xml.c_str();
        EXPECT_EQ(compiled->ComponentAttr("b", "UITextComponent", "fontFamily"), "Roboto");
        EXPECT_EQ(compiled->ComponentAttr("b", "UITextComponent", "fontWeight"), "700");
        EXPECT_EQ(compiled->ComponentAttr("b", "UITextComponent", "textShadow"), "0,1,#000000FF") << "the colour may come first";
        EXPECT_EQ(compiled->ComponentAttr("b", "UITextComponent", "textOutline"), "1,#FFFFFFFF");
        EXPECT_EQ(compiled->Attr("b", "hoverColor"), "48,48,48,255");
        EXPECT_TRUE(compiled->report.issues.empty());
        const auto* text = Require(compiled->Element("b")).GetComponent<UITextComponent>();
        ASSERT_NE(text, nullptr);
        EXPECT_EQ(text->fontWeight, 700);
        EXPECT_FLOAT_EQ(text->textEffects.shadowOffsetY, 1.0f);
    }

    TEST_F(UIWebTest, TheTextPropertiesAreInheritedFromAContainerAndAChildMayChangeThem) {
        const auto compiled = Compile(R"(<div id="box"><span id="a">A</span><span id="b" class="plain">B</span><button id="c" data-action="X">C</button></div>)",
                                      "#box { font-weight: 700; font-family: \"Russo One\"; text-shadow: 1px 1px #000; -be-text-outline: 2px #fff } "
                                      ".plain { font-weight: normal; text-shadow: none; -be-text-outline: none; font-family: sans-serif }");
        ASSERT_FALSE(compiled->deserializeErrors) << compiled->xml.c_str();
        EXPECT_FALSE(compiled->HasComponentAttr("box", "UITextComponent", "fontWeight")) << "a group has no text";
        EXPECT_FALSE(compiled->HasComponentAttr("box", "UITextComponent", "textShadow"));
        EXPECT_EQ(compiled->ComponentAttr("a", "UITextComponent", "fontWeight"), "700");
        EXPECT_EQ(compiled->ComponentAttr("a", "UITextComponent", "fontFamily"), "Russo One");
        EXPECT_EQ(compiled->ComponentAttr("a", "UITextComponent", "textOutline"), "2,#FFFFFFFF");
        EXPECT_EQ(compiled->ComponentAttr("c", "UITextComponent", "textShadow"), "1,1,#000000FF") << "a button's text follows the container too";
        EXPECT_FALSE(compiled->HasComponentAttr("b", "UITextComponent", "fontWeight"));
        EXPECT_FALSE(compiled->HasComponentAttr("b", "UITextComponent", "fontFamily"));
        EXPECT_FALSE(compiled->HasComponentAttr("b", "UITextComponent", "textShadow"));
        EXPECT_FALSE(compiled->HasComponentAttr("b", "UITextComponent", "textOutline"));
        EXPECT_TRUE(compiled->report.issues.empty());
    }

    TEST_F(UIWebTest, ImportantAndAPathAndTheNumbersOfAWeight) {
        const auto compiled =
            Compile(R"(<span id="a" style="font-weight: 300">A</span><span id="b" class="x" style="font-weight: 400">B</span><span id="c" style="font-family: assets/fonts/Other.ttf">C</span>)",
                    ".x { font-weight: 900 !important }");
        ASSERT_FALSE(compiled->deserializeErrors) << compiled->xml.c_str();
        EXPECT_EQ(compiled->ComponentAttr("a", "UITextComponent", "fontWeight"), "300");
        EXPECT_EQ(compiled->ComponentAttr("b", "UITextComponent", "fontWeight"), "900") << "!important beats style=\"\"";
        EXPECT_EQ(compiled->ComponentAttr("c", "UITextComponent", "font"), "assets/fonts/Other.ttf");
        EXPECT_FALSE(compiled->HasComponentAttr("c", "UITextComponent", "fontFamily"));
        EXPECT_TRUE(compiled->report.issues.empty());
    }

    TEST_F(UIWebTest, BolderALightWeightABlurAndSeveralShadowsAreReported) {
        const auto compiled = Compile(R"(<span id="a" class="a">A</span><span id="b" class="b">B</span><span id="c" class="c">C</span><span id="d" class="d">D</span><span id="e" class="e">E</span>)",
                                      ".a { font-weight: bolder } .b { text-shadow: 1px 1px 4px #000 } .c { text-shadow: 1px 1px #000, 2px 2px #fff } .d { font-weight: 450; }"
                                      " .e { text-shadow: 1px 1px; -be-text-outline: -1px #000 }");
        ASSERT_FALSE(compiled->deserializeErrors) << compiled->xml.c_str();
        EXPECT_EQ(compiled->IssuesMentioning("font-weight: bolder"), 1u);
        EXPECT_EQ(compiled->IssuesMentioning("font-weight: 450"), 1u);
        EXPECT_EQ(compiled->IssuesMentioning("blur"), 1u);
        EXPECT_EQ(compiled->IssuesMentioning("several text shadows"), 1u);
        EXPECT_EQ(compiled->IssuesMentioning("text-shadow: 1px 1px'"), 1u) << "no colour is not understood";
        EXPECT_EQ(compiled->IssuesMentioning("-be-text-outline: -1px"), 1u);
        EXPECT_FALSE(compiled->HasComponentAttr("a", "UITextComponent", "fontWeight"));
        EXPECT_EQ(compiled->ComponentAttr("b", "UITextComponent", "textShadow"), "1,1,#000000FF") << "a blurred shadow is drawn hard";
        EXPECT_EQ(compiled->ComponentAttr("c", "UITextComponent", "textShadow"), "1,1,#000000FF") << "the first of several";
        EXPECT_FALSE(compiled->HasComponentAttr("e", "UITextComponent", "textShadow"));
        EXPECT_FALSE(compiled->HasComponentAttr("e", "UITextComponent", "textOutline"));
    }

    TEST_F(UIWebTest, AStringReferenceIsTextLikeAVariableAndReachesTheXmlUntouched) {
        const auto compiled = Compile(R"(<button id="b" data-action="Start">{#menu.start}</button><span id="s">{#score.title}: {score}</span><p id="q">{{#menu.start}}</p>)");
        ASSERT_FALSE(compiled->deserializeErrors) << compiled->xml.c_str();
        EXPECT_EQ(compiled->Find("b").attribute("type").as_string(), String("UIElement"));
        EXPECT_EQ(compiled->ComponentAttr("b", "UITextComponent", "text"), "{#menu.start}");
        EXPECT_EQ(compiled->Find("s").attribute("type").as_string(), String("UIElement"));
        EXPECT_EQ(compiled->ComponentAttr("s", "UITextComponent", "text"), "{#score.title}: {score}");
        EXPECT_EQ(compiled->ComponentAttr("q", "UITextComponent", "text"), "{{#menu.start}}") << "an escaped brace stays escaped";
        EXPECT_TRUE(compiled->report.issues.empty());

        UIStrings& strings = CoreManager::GetUIStrings();
        strings.Set("en"_intern, "menu.start", "Start");
        strings.Set("en"_intern, "score.title", "Score");
        strings.Set("de"_intern, "menu.start", "Los");
        strings.Set("de"_intern, "score.title", "Punkte");
        CoreManager::GetUIVars().Set("score"_intern, 3);
        auto* button = Require(compiled->Element("b")).GetComponent<UITextComponent>();
        auto* span = Require(compiled->Element("s")).GetComponent<UITextComponent>();
        auto* quoted = Require(compiled->Element("q")).GetComponent<UITextComponent>();
        ASSERT_NE(button, nullptr) << compiled->xml.c_str();
        ASSERT_NE(span, nullptr);
        ASSERT_NE(quoted, nullptr);
        EXPECT_EQ(button->GetDisplayText(), "Start");
        EXPECT_EQ(span->GetDisplayText(), "Score: 3");
        EXPECT_EQ(quoted->GetDisplayText(), "{#menu.start}");
        strings.SetLanguage("de"_intern);
        EXPECT_EQ(button->GetDisplayText(), "Los");
        EXPECT_EQ(span->GetDisplayText(), "Punkte: 3");
    }

    TEST_F(UIWebTest, PointerEventsDecideWhetherAGroupTakesClicks) {
        const auto compiled = Compile(R"(<div id="plain"></div><div id="plate"></div><div id="through"></div><div id="solid"></div>)",
                                      "#plate { background: red } #through { background: red; pointer-events: none } #solid { pointer-events: auto }");
        EXPECT_FALSE(compiled->Has("plain", "blocksInput")) << "a group with no background must not swallow the clicks of the game under it";
        EXPECT_EQ(compiled->Attr("plate", "blocksInput"), "true");
        EXPECT_FALSE(compiled->Has("through", "blocksInput"));
        EXPECT_EQ(compiled->Attr("solid", "blocksInput"), "true");
    }

    TEST_F(UIWebTest, ButtonStates) {
        const auto compiled = Compile(R"(<button id="b" action="Go" disabled>Go</button>)",
                                      "button { background: #202020 } button:hover { background: #303030 } button:active { background: #101010 } button:disabled { background: #555555 }");
        EXPECT_EQ(compiled->Attr("b", "color"), "32,32,32,255");
        EXPECT_EQ(compiled->Attr("b", "hoverColor"), "48,48,48,255");
        EXPECT_EQ(compiled->Attr("b", "pressedColor"), "16,16,16,255");
        EXPECT_EQ(compiled->Attr("b", "disabledColor"), "85,85,85,255");
        EXPECT_EQ(compiled->ComponentAttr("b", "UIInputClicker", "disabled"), "true");
        EXPECT_EQ(compiled->ComponentAttr("b", "UIInputClicker", "action"), "Go") << "action works as well as data-action";
        EXPECT_TRUE(compiled->report.issues.empty());
    }

    TEST_F(UIWebTest, AButtonCompilesToWhatTheMigrationStepWritesForTheSameAttributes) {
        const auto compiled = Compile(R"(<button id="b" data-action="Go" data-value="v" disabled title="Tip">Go</button>)",
                                      "#b { width: 120px; height: 56px; font-size: 24px; color: #010203; font-weight: 700; background: #202020 } #b:hover { background: #303030 }");
        ASSERT_FALSE(compiled->deserializeErrors) << compiled->xml.c_str();
        EXPECT_TRUE(compiled->report.issues.empty());
        // The element step 1 of the content migration makes of `<element type="UIButton" name="b" width="120" height="56" text="Go" fontSize="24" textColor="1,2,3,255" fontWeight="700"
        // action="Go" value="v" disabled="true" tooltip="Tip" color="32,32,32,255" hoverColor="48,48,48,255"/>`
        constexpr const char* kStepOutput = R"(<element type="UIElement" name="b" width="120" height="56" fontSize="24" color="32,32,32,255" hoverColor="48,48,48,255">
  <components>
    <component type="UITextComponent" text="Go" fontWeight="700" textColor="1,2,3,255" align="Center" verticalAlign="Center" wrap="false"/>
    <component type="UIInputClicker" action="Go" value="v" disabled="true"/>
    <component type="UITooltipComponent" text="Tip"/>
  </components>
</element>)";
        pugi::xml_document reference;
        ASSERT_TRUE(reference.load_string(kStepOutput));
        ExpectSameAttributes(reference.child("element"), compiled->Find("b"));
        EXPECT_EQ(compiled->report.elements, 1u);
    }

    TEST_F(UIWebTest, TheIconFormsAreTheOnesTheMigrationStepWrites) {
        const auto compiled = Compile(R"(<button id="Left" data-icon="Settings" data-action="Opt">Options</button><button id="Only" data-icon="Settings" title="Options" data-action="Opt"></button>)",
                                      "#Left { width: 136px; height: 56px; font-size: 24px; background: #202020 } #Only { width: 56px; height: 56px; background: #202020; -be-icon-color: #ffcc00 }");
        ASSERT_FALSE(compiled->deserializeErrors) << compiled->xml.c_str();
        EXPECT_TRUE(compiled->report.issues.empty());
        // What step 1 of the content migration makes of the two `UIButton`s with the same attributes (`icon`, `text`, `fontSize`, `iconTint`, `tooltip`)
        constexpr const char* kStepOutput = R"(<elements>
  <element type="UIElement" name="Left" width="136" height="56" color="32,32,32,255" layout="Stack" direction="Horizontal" padding="8,0,0,0" spacing="6" crossAlign="Center">
    <components><component type="UIInputClicker" action="Opt"/></components>
    <children>
      <element type="UIElement" name="LeftIcon" height="50%" aspectRatio="1"><components><component type="UIImageComponent" sprite="Settings"/></components></element>
      <element type="UIElement" name="LeftCaption" flex="1" height="100%" fontSize="24">
        <components><component type="UITextComponent" text="Options" align="Center" verticalAlign="Center" wrap="false"/></components>
      </element>
    </children>
  </element>
  <element type="UIElement" name="Only" width="56" height="56" color="32,32,32,255">
    <components><component type="UIInputClicker" action="Opt"/><component type="UITooltipComponent" text="Options"/></components>
    <children>
      <element type="UIElement" name="OnlyIcon" anchor="Center" width="60%" height="60%" aspectRatio="1">
        <components><component type="UIImageComponent" sprite="Settings" tint="255,204,0,255"/></components>
      </element>
    </children>
  </element>
</elements>)";
        pugi::xml_document reference;
        ASSERT_TRUE(reference.load_string(kStepOutput));
        const pugi::xml_node actual = compiled->document.child("ui").child("elements");
        pugi::xml_node actualElement = actual.first_child();
        for (pugi::xml_node expected : reference.child("elements").children()) {
            ASSERT_TRUE(actualElement);
            ExpectSameAttributes(expected, actualElement);
            actualElement = actualElement.next_sibling();
        }
        EXPECT_FALSE(actualElement);
    }

    TEST_F(UIWebTest, ASegmentOfAGroupIsComposedLikeTheButtonBesideIt) {
        const auto compiled =
            Compile(R"(<div id="g" data-widget="segmented" data-bind="v"><button id="a" data-value="x" data-action="Pick">A</button></div><button id="b" data-action="Go">Go</button>)",
                    "#g { display: flex; height: 56px } #b { height: 56px }");
        ASSERT_FALSE(compiled->deserializeErrors) << compiled->xml.c_str();
        EXPECT_EQ(compiled->Attr("a", "type"), "UIElement");
        EXPECT_EQ(compiled->ComponentAttr("a", "UITextComponent", "text"), "A");
        EXPECT_EQ(compiled->ComponentAttr("a", "UIInputClicker", "action"), "Pick");
        EXPECT_EQ(compiled->ComponentAttr("a", "UIInputClicker", "value"), "x");
        EXPECT_EQ(compiled->Attr("b", "type"), "UIElement");
        EXPECT_NE(Require(compiled->Element("g")).Cast<UISegmented>(), nullptr);
        EXPECT_NE(Require(compiled->Element("a")).GetComponent<UIInputClicker>(), nullptr) << "the group finds its segments by the clicker";
        EXPECT_NE(Require(compiled->Element("b")).GetComponent<UIInputClicker>(), nullptr);
        EXPECT_TRUE(compiled->report.issues.empty());
    }

    // ---- the box: corners, border, gradient, shadow, glow ---------------------------------------------------------------------

    namespace {

        /// The box of an element of a compile, compared with the one the XML of the same attributes makes
        UIBoxStyle BoxOf(const Compiled& compiled, const char* name) {
            const UIElement* element = compiled.Element(name);
            EXPECT_NE(element, nullptr) << name;
            return element != nullptr ? element->box : UIBoxStyle{};
        }

        UIBoxStyle BoxFromXml(const char* attributes) {
            const String xml = Format("<ui><elements><element type=\"UIElement\" name=\"x\" {}/></elements></ui>", attributes);
            const UIScreenContent content = ReadXml(xml);
            EXPECT_EQ(content.elements.size(), 1u);
            return content.elements.empty() ? UIBoxStyle{} : content.elements[0]->box;
        }

        bool HasBoxAttribute(const Compiled& compiled, const char* name) {
            for (const char* key : {"cornerRadius", "borderWidth", "borderColor", "gradientDirection", "gradientColor", "shadow", "glow", "highlight", "partShape"}) {
                if (compiled.Has(name, key)) {
                    return true;
                }
            }
            return false;
        }

    }  // namespace

    TEST_F(UIWebTest, EachBoxPropertyAloneGivesItsAttributeAndTheBoxOfTheXml) {
        const auto compiled = Compile(R"(<div id="radius"></div><div id="border"></div><div id="gradient"></div><div id="shadow"></div><div id="highlight"></div><div id="plain"></div>)", R"(
#radius    { border-radius: 8px 4px; }
#border    { border: 2px solid #ffcc00; }
#gradient  { background: linear-gradient(to right, #112233, #445566); }
#shadow    { box-shadow: 0 2px 6px 1px rgba(0, 0, 0, .5); }
#highlight { -be-highlight: #ffffff40; }
)");
        EXPECT_TRUE(compiled->report.issues.empty()) << compiled->report.issues[0].message.c_str();
        EXPECT_FALSE(compiled->deserializeErrors) << compiled->xml.c_str();

        EXPECT_EQ(compiled->Attr("radius", "cornerRadius"), "8,4,8,4");
        EXPECT_EQ(BoxOf(*compiled, "radius"), BoxFromXml("cornerRadius=\"8,4,8,4\""));

        EXPECT_EQ(compiled->Attr("border", "borderWidth"), "2");
        EXPECT_EQ(compiled->Attr("border", "borderColor"), "255,204,0,255");
        EXPECT_EQ(BoxOf(*compiled, "border"), BoxFromXml("borderWidth=\"2\" borderColor=\"255,204,0,255\""));

        EXPECT_EQ(compiled->Attr("gradient", "color"), "17,34,51,255");
        EXPECT_EQ(compiled->Attr("gradient", "gradientColor"), "68,85,102,255");
        EXPECT_EQ(compiled->Attr("gradient", "gradientDirection"), "Horizontal");
        EXPECT_EQ(BoxOf(*compiled, "gradient"), BoxFromXml("gradientDirection=\"Horizontal\" gradientColor=\"68,85,102,255\""));
        EXPECT_EQ(Require(compiled->Element("gradient")).color.r, 17);

        EXPECT_EQ(compiled->Attr("shadow", "shadow"), "0,2,6,1,#00000080");
        EXPECT_FALSE(compiled->Has("shadow", "glow"));
        EXPECT_EQ(BoxOf(*compiled, "shadow"), BoxFromXml("shadow=\"0,2,6,1,#00000080\""));

        EXPECT_EQ(compiled->Attr("highlight", "highlight"), "255,255,255,64");
        EXPECT_EQ(BoxOf(*compiled, "highlight"), BoxFromXml("highlight=\"255,255,255,64\""));

        EXPECT_FALSE(HasBoxAttribute(*compiled, "plain")) << "no box property, no box attribute";
        EXPECT_TRUE(BoxOf(*compiled, "plain") == UIBoxStyle{});
    }

    TEST_F(UIWebTest, ACardWithRadiusBorderGradientAndTwoShadowLayers) {
        const auto compiled = Compile(R"(<div id="card" class="card"></div>)", R"(
.card { left: 10px; top: 10px; width: 120px; height: 60px; border-radius: 12px; border: 1px solid #ffffff80;
        background: linear-gradient(180deg, #304050, #102030); box-shadow: 0 0 10px 2px #ffd700a0, 0 4px 8px #000000c0; }
)");
        EXPECT_TRUE(compiled->report.issues.empty());
        EXPECT_EQ(compiled->Attr("card", "cornerRadius"), "12");
        EXPECT_EQ(compiled->Attr("card", "gradientDirection"), "Vertical");
        // CSS paints the first layer on top; the engine paints the glow over the shadow
        EXPECT_EQ(compiled->Attr("card", "glow"), "0,0,10,2,#FFD700A0");
        EXPECT_EQ(compiled->Attr("card", "shadow"), "0,4,8,0,#000000C0");
        const UIBoxStyle expected = BoxFromXml(
            R"(cornerRadius="12" borderWidth="1" borderColor="255,255,255,128" gradientDirection="Vertical" gradientColor="16,32,48,255" glow="0,0,10,2,#FFD700A0" shadow="0,4,8,0,#000000C0")");
        EXPECT_EQ(BoxOf(*compiled, "card"), expected);
        EXPECT_EQ(compiled->Attr("card", "color"), "48,64,80,255");

        LaidOut web(compiled->content);
        web.At(1280.0f, 720.0f);
        EXPECT_NEAR(Require(web.Find("card")).rect.w, 120.0f, kTolerance) << "the box paint is not layout";
    }

    TEST_F(UIWebTest, APillIsARadiusOfAThousandPixels) {
        const auto compiled = Compile(R"(<button id="b" data-action="Go">Go</button>)", "#b { width: 120px; height: 40px; border-radius: 999px; background: #336699 }");
        EXPECT_EQ(compiled->Attr("b", "cornerRadius"), "999");
        EXPECT_EQ(Require(compiled->Element("b")).box.cornerRadius, UICorners::Uniform(999.0f));
        EXPECT_TRUE(compiled->report.issues.empty());
    }

    TEST_F(UIWebTest, LonghandsAndShorthandsOfTheBoxAreOneCascadeByOrder) {
        const auto compiled = Compile(R"(<div id="a"></div><div id="b"></div><div id="c"></div>)", R"(
#a { border-top-left-radius: 20px; border-radius: 4px; }
#b { border-radius: 4px; border-top-left-radius: 20px; border-bottom-right-radius: 9px; }
#c { border: 3px solid red; border-width: 5px; border-color: blue; }
)");
        EXPECT_TRUE(compiled->report.issues.empty());
        EXPECT_EQ(compiled->Attr("a", "cornerRadius"), "4") << "the shorthand after the longhand wins";
        EXPECT_EQ(compiled->Attr("b", "cornerRadius"), "20,4,9,4") << "a longhand after the shorthand changes one corner";
        EXPECT_EQ(compiled->Attr("c", "borderWidth"), "5");
        EXPECT_EQ(compiled->Attr("c", "borderColor"), "0,0,255,255");

        const auto style = Compile(R"(<div id="a"></div><div id="b"></div><div id="c"></div>)", R"(
#a { border: 3px solid red; border-style: none; }
#b { border: 3px solid red; border: none; }
#c { border: 3px solid red; border-width: 0; }
)");
        EXPECT_FALSE(HasBoxAttribute(*style, "a"));
        EXPECT_FALSE(HasBoxAttribute(*style, "b"));
        EXPECT_FALSE(HasBoxAttribute(*style, "c"));
        EXPECT_TRUE(style->report.issues.empty());
    }

    TEST_F(UIWebTest, ABackgroundAfterAGradientResetsIt) {
        const auto compiled = Compile(R"(<div id="a"></div><div id="b"></div><div id="c"></div>)", R"(
#a { background: linear-gradient(red, blue); background: #123456; }
#b { background-image: linear-gradient(red, blue); background-color: #123456; }
#c { background: linear-gradient(red, blue); background-image: none; }
)");
        EXPECT_TRUE(compiled->report.issues.empty());
        EXPECT_FALSE(compiled->Has("a", "gradientColor"));
        EXPECT_EQ(compiled->Attr("a", "color"), "18,52,86,255");
        // The gradient is the image over the color: the color has no effect while the gradient is set
        EXPECT_EQ(compiled->Attr("b", "color"), "255,0,0,255");
        EXPECT_EQ(compiled->Attr("b", "gradientColor"), "0,0,255,255");
        EXPECT_FALSE(compiled->Has("c", "gradientColor"));
    }

    TEST_F(UIWebTest, AGradientBesideASpriteGivesBoth) {
        const auto compiled = Compile(R"(<div id="a"></div>)", "#a { width: 50px; height: 50px; background: linear-gradient(red, blue) url(Panel9) }");
        EXPECT_TRUE(compiled->report.issues.empty());
        EXPECT_EQ(compiled->Find("a").attribute("type").as_string(), String("UIPanel"));
        EXPECT_EQ(compiled->Attr("a", "sprite"), "Panel9");
        EXPECT_EQ(compiled->Attr("a", "gradientColor"), "0,0,255,255");
        EXPECT_EQ(compiled->Attr("a", "color"), "255,0,0,255");
    }

    TEST_F(UIWebTest, TheShapeOfThePartsIsForTheWidgetsOnly) {
        const auto compiled = Compile(
            R"(<div id="t" data-widget="toggle">T</div><div id="s" data-widget="slider"></div><div id="p" data-widget="progress"></div><div id="d"></div><div id="sq" data-widget="toggle">T</div>)",
            "#t, #s, #p, #d { -be-shape: round } #sq { -be-shape: Square }");
        EXPECT_EQ(compiled->ComponentAttr("tSwitch", "UISwitchComponent", "partShape"), "Round");
        EXPECT_EQ(compiled->ComponentAttr("s", "UISliderComponent", "partShape"), "Round");
        EXPECT_EQ(compiled->Attr("p", "partShape"), "Round");
        EXPECT_FALSE(compiled->Has("d", "partShape"));
        EXPECT_FALSE(compiled->Component("sqSwitch", "UISwitchComponent").attribute("partShape")) << "Square is the default";
        EXPECT_EQ(compiled->IssuesMentioning("-be-shape applies to a toggle, slider or progress bar only"), 1u);
        EXPECT_EQ(compiled->report.issues.size(), 1u);
        EXPECT_FALSE(compiled->deserializeErrors) << compiled->xml.c_str();
        EXPECT_EQ(Require(Require(compiled->Element("tSwitch")).GetComponent<UISwitchComponent>()).partShape, UIPartShape::Round);
        EXPECT_EQ(Require(Require(compiled->Element("s")).GetComponent<UISliderComponent>()).partShape, UIPartShape::Round);
        EXPECT_EQ(Require(compiled->Element("p")).Cast<UIProgressBar>()->partShape, UIPartShape::Round);
    }

    TEST_F(UIWebTest, AToggleWithATextColorGetsTheTrackAndThumbTheClassDerivedFromIt) {
        const auto compiled = Compile(R"(<div id="dark" data-widget="toggle">A</div><div id="white" data-widget="toggle">B</div><div id="given" data-widget="toggle">C</div>
<div id="themed" data-widget="toggle">D</div><div id="plain" data-widget="toggle">E</div>)",
                                      R"(
#dark   { color: rgb(190, 196, 190); }
#white  { color: #ffffff; }
#given  { color: rgb(10, 20, 30); -be-track-color: rgb(1, 2, 3); }
#themed { color: var(--text); -be-track-color: var(--muted); }
)");
        ASSERT_FALSE(compiled->deserializeErrors) << compiled->xml.c_str();
        EXPECT_TRUE(compiled->report.issues.empty()) << compiled->report.issues[0].message.c_str();
        // The same numbers as step 3 of the content migration: the text colour at the alpha of UISwitchComponent::kOffTrackAlpha (cut, not rounded), and the text colour
        EXPECT_EQ(compiled->ComponentAttr("darkSwitch", "UISwitchComponent", "trackColor"), "190,196,190,89");
        EXPECT_EQ(compiled->ComponentAttr("darkSwitch", "UISwitchComponent", "thumbColor"), "190,196,190,255");
        EXPECT_EQ(compiled->ComponentAttr("darkCaption", "UITextComponent", "textColor"), "190,196,190,255");
        EXPECT_TRUE(compiled->Component("whiteSwitch", "UISwitchComponent").attribute("trackColor").empty()) << "a white caption is what the switch assumes";
        EXPECT_TRUE(compiled->Component("whiteSwitch", "UISwitchComponent").attribute("thumbColor").empty());
        EXPECT_EQ(compiled->ComponentAttr("givenSwitch", "UISwitchComponent", "trackColor"), "1,2,3,255") << "the author's colour stays";
        EXPECT_EQ(compiled->ComponentAttr("givenSwitch", "UISwitchComponent", "thumbColor"), "10,20,30,255");
        EXPECT_EQ(compiled->ComponentAttr("themedSwitch", "UISwitchComponent", "trackColor"), "@muted");
        EXPECT_EQ(compiled->ComponentAttr("themedSwitch", "UISwitchComponent", "thumbColor"), "@text") << "a token is copied to the thumb";
        EXPECT_TRUE(compiled->Component("plainSwitch", "UISwitchComponent").attribute("thumbColor").empty());
    }

    TEST_F(UIWebTest, AThemeTokenTextColorOfAToggleNeedsATrackColor) {
        const auto compiled = Compile(R"(<div id="t" data-widget="toggle">A</div>)", "#t { color: var(--text); }");
        EXPECT_EQ(compiled->IssuesMentioning("needs -be-track-color"), 1u);
        EXPECT_EQ(compiled->ComponentAttr("tSwitch", "UISwitchComponent", "thumbColor"), "@text");
    }

    TEST_F(UIWebTest, ALayoutOnAToggleIsLeftOutAndAFontSizeVariantMovesToTheCaption) {
        const auto compiled = Compile(R"(<div id="t" data-widget="toggle">A</div>)", R"(
#t { display: flex; gap: 20px; height: 50px; font-size: 20px; }
@media (max-width: 480px) { #t { font-size: 14px; } }
)");
        EXPECT_EQ(compiled->IssuesMentioning("lays its caption and switch out itself"), 2u) << "display: flex and gap";
        EXPECT_EQ(compiled->Attr("t", "spacing"), "8");
        EXPECT_EQ(compiled->Attr("t", "direction"), "Horizontal");
        EXPECT_EQ(compiled->Attr("tCaption", "fontSize"), "20");
        EXPECT_FALSE(compiled->Has("t", "fontSize"));
        ASSERT_FALSE(compiled->deserializeErrors) << compiled->xml.c_str();
        const String& xml = compiled->xml;
        EXPECT_NE(xml.find(R"(<set element="tCaption" fontSize="14")"), String::npos) << xml;
        EXPECT_EQ(xml.find(R"(<set element="t" fontSize)"), String::npos) << xml;
    }

    // ---- the icon and the tooltip of a button ----------------------------------------------------------------------------------

    namespace {

        constexpr const char* kIconButtonsHtml = R"(
<div id="Bar">
  <button id="Only" data-icon="Settings" title="Options" data-action="Opt"></button>
  <button id="Left" data-icon="Settings" data-action="Opt">Options</button>
  <button id="Above" data-icon="Settings" data-icon-position="above" title="{#opt.tip}" data-action="Opt">Options</button>
  <button id="Plain" data-action="Opt">Plain</button>
</div>)";

        constexpr const char* kIconButtonsCss = R"(
#Bar { anchor: top-left; left: 16px; top: 16px; width: 240px; height: 150px; display: flex; flex-wrap: wrap; gap: 12px; }
#Only { width: 56px; height: 56px; -be-icon-color: #ffcc00; }
#Left { width: 136px; height: 56px; }
#Above { width: 100px; height: 72px; }
#Plain { width: 80px; height: 56px; }
)";

    }  // namespace

    TEST_F(UIWebTest, AnIconButtonCompilesToTheComposedFormsWithTheIconInAChild) {
        const auto compiled = Compile(kIconButtonsHtml, kIconButtonsCss);
        // the one note: `above` has no composed form
        EXPECT_EQ(compiled->report.issues.size(), 1u) << compiled->xml.c_str();
        EXPECT_EQ(compiled->IssuesMentioning("data-icon-position=\"above\" is not supported on a <button> yet"), 1u);
        ASSERT_FALSE(compiled->deserializeErrors) << compiled->xml.c_str();

        EXPECT_EQ(compiled->Attr("Only", "type"), "UIElement");
        for (const char* key : {"icon", "iconTint", "iconPlacement", "tooltip", "text", "layout"}) {
            EXPECT_FALSE(compiled->Has("Only", key)) << key;
        }
        EXPECT_EQ(compiled->Attr("OnlyIcon", "anchor"), "Center");
        const String onlyShare = Format("{}%", std::lround(UIImageComponent::kIconOnlyShare * 100.0f));
        EXPECT_EQ(compiled->Attr("OnlyIcon", "width"), onlyShare);
        EXPECT_EQ(compiled->Attr("OnlyIcon", "height"), onlyShare);
        EXPECT_EQ(compiled->Attr("OnlyIcon", "aspectRatio"), "1");
        EXPECT_EQ(compiled->ComponentAttr("OnlyIcon", "UIImageComponent", "sprite"), "Settings");
        EXPECT_EQ(compiled->ComponentAttr("OnlyIcon", "UIImageComponent", "tint"), "255,204,0,255");
        EXPECT_EQ(compiled->ComponentAttr("Only", "UIInputClicker", "action"), "Opt");
        EXPECT_EQ(compiled->ComponentAttr("Only", "UITooltipComponent", "text"), "Options");
        EXPECT_TRUE(compiled->Component("Only", "UITextComponent").empty()) << "no caption, no text component";

        EXPECT_EQ(compiled->Attr("Left", "layout"), "Stack");
        EXPECT_EQ(compiled->Attr("Left", "direction"), "Horizontal");
        EXPECT_EQ(compiled->Attr("Left", "padding"), Format("{},0,0,0", UIImageComponent::kIconPadding));
        EXPECT_EQ(compiled->Attr("Left", "spacing"), Format("{}", UIImageComponent::kIconGap));
        EXPECT_EQ(compiled->Attr("Left", "crossAlign"), "Center");
        EXPECT_EQ(compiled->Attr("LeftIcon", "height"), Format("{}%", std::lround(UIImageComponent::kIconWithTextShare * 100.0f)));
        EXPECT_EQ(compiled->Attr("LeftIcon", "aspectRatio"), "1");
        EXPECT_FALSE(compiled->Has("LeftIcon", "width"));
        EXPECT_FALSE(compiled->Has("LeftIcon", "anchor"));
        EXPECT_EQ(compiled->Attr("LeftCaption", "flex"), "1");
        EXPECT_EQ(compiled->Attr("LeftCaption", "height"), "100%");
        EXPECT_EQ(compiled->ComponentAttr("LeftCaption", "UITextComponent", "text"), "Options");
        EXPECT_EQ(compiled->ComponentAttr("LeftCaption", "UITextComponent", "align"), "Center");
        EXPECT_FALSE(compiled->Has("LeftIcon", "text"));
        EXPECT_TRUE(compiled->Component("Left", "UITextComponent").empty()) << "the text is the caption's";
        EXPECT_TRUE(compiled->Component("Left", "UITooltipComponent").empty());
        EXPECT_FALSE(compiled->Component("LeftIcon", "UIImageComponent").attribute("tint")) << "no tint: the icon follows the text colour";

        EXPECT_EQ(compiled->Attr("Above", "layout"), "Stack");
        EXPECT_EQ(compiled->ComponentAttr("Above", "UITooltipComponent", "text"), "{#opt.tip}");
        EXPECT_NE(compiled->Find("AboveCaption"), pugi::xml_node());

        EXPECT_FALSE(compiled->Find("Plain").child("children"));
        EXPECT_FALSE(compiled->Has("Plain", "layout"));

        const UIElement* only = compiled->Element("Only");
        ASSERT_NE(only, nullptr);
        ASSERT_EQ(only->children.size(), 1u);
        const auto* image = only->children[0]->GetComponent<UIImageComponent>();
        ASSERT_NE(image, nullptr);
        EXPECT_EQ(image->sprite, "Settings"_intern);
        EXPECT_EQ(image->tint.r, 255);
        EXPECT_EQ(image->tint.g, 204);
        const UIElement* left = compiled->Element("Left");
        ASSERT_NE(left, nullptr);
        EXPECT_EQ(left->children.size(), 2u);
        EXPECT_EQ(compiled->report.elements, 10u) << "Bar, three icon buttons with two children or one, a plain button";
    }

    TEST_F(UIWebTest, AnIconWithoutAnIconColorTakesTheTextColorAndAnIconOnlyButtonKeepsItForItsBar) {
        const auto compiled = Compile(R"(<button id="a" data-icon="Star"></button><button id="b" data-icon="Star"></button>)", "#a { color: #ff0000 } #b { }");
        ASSERT_FALSE(compiled->deserializeErrors) << compiled->xml.c_str();
        EXPECT_EQ(compiled->ComponentAttr("aIcon", "UIImageComponent", "tint"), "255,0,0,255");
        EXPECT_EQ(compiled->ComponentAttr("a", "UITextComponent", "textColor"), "255,0,0,255") << "the bar of a selected button takes it";
        EXPECT_EQ(compiled->Component("a", "UITextComponent").attribute("text"), pugi::xml_attribute()) << "a colour and nothing else";
        EXPECT_FALSE(compiled->Component("bIcon", "UIImageComponent").empty());
        EXPECT_FALSE(compiled->Has("bIcon", "tint"));
        EXPECT_TRUE(compiled->Component("b", "UITextComponent").empty());
        EXPECT_TRUE(compiled->report.issues.empty());
    }

    TEST_F(UIWebTest, AnIconButtonWithoutAnIdHasChildrenWithoutNames) {
        const auto compiled = Compile(R"(<button data-icon="Star">Go</button>)");
        ASSERT_FALSE(compiled->deserializeErrors) << compiled->xml.c_str();
        const pugi::xml_node button = compiled->document.child("ui").child("elements").child("element");
        ASSERT_TRUE(button);
        size_t children = 0;
        for (pugi::xml_node child : button.child("children").children()) {
            EXPECT_TRUE(child.attribute("name").empty());
            ++children;
        }
        EXPECT_EQ(children, 2u);
    }

    TEST_F(UIWebTest, AFlexOnAnIconButtonIsLeftOutAndReported) {
        const auto compiled = Compile(R"(<button id="b" data-icon="Star">Go</button>)", "#b { display: flex; gap: 20px; padding: 4px; width: 120px; height: 56px }");
        ASSERT_FALSE(compiled->deserializeErrors) << compiled->xml.c_str();
        EXPECT_EQ(compiled->IssuesMentioning("lays its icon and caption out itself"), 1u);
        EXPECT_EQ(compiled->Attr("b", "spacing"), "6") << "the form's own";
        EXPECT_EQ(compiled->Attr("b", "padding"), "8,0,0,0");
    }

    TEST_F(UIWebTest, AnIconSegmentIsTheIconFormAndTheVariableSelectsIt) {
        const auto compiled = Compile(
            R"(<div id="g" data-widget="segmented" data-bind="v"><button id="a" data-value="x" data-icon="Star" title="T">A</button><button id="b" data-value="y" data-icon="Star"></button></div>)",
            "div { display: flex; height: 56px } button { flex: 1; color: #112233 } #a { -be-icon-color: #fff } #a:checked { background: #405060 }");
        ASSERT_FALSE(compiled->deserializeErrors) << compiled->xml.c_str();
        EXPECT_FALSE(compiled->report.HasIssues()) << compiled->report.issues[0].message.c_str();
        EXPECT_EQ(compiled->Attr("a", "type"), "UIElement");
        EXPECT_EQ(compiled->Attr("a", "selectedColor"), "64,80,96,255");
        EXPECT_EQ(compiled->ComponentAttr("aIcon", "UIImageComponent", "sprite"), "Star");
        EXPECT_EQ(compiled->ComponentAttr("aIcon", "UIImageComponent", "tint"), "255,255,255,255");
        EXPECT_EQ(compiled->ComponentAttr("aCaption", "UITextComponent", "text"), "A");
        EXPECT_EQ(compiled->ComponentAttr("a", "UITooltipComponent", "text"), "T");
        EXPECT_EQ(compiled->ComponentAttr("b", "UITextComponent", "textColor"), "17,34,51,255") << "an icon-only segment keeps the colour for its bar";

        auto* group = Require(compiled->Element("g")).Cast<UISegmented>();
        UIElement* a = compiled->Element("a");
        UIElement* b = compiled->Element("b");
        ASSERT_TRUE(group != nullptr && a != nullptr && b != nullptr);
        CoreManager::GetUIVars().Set("v"_intern, "x");
        group->SyncChildren();
        EXPECT_TRUE(a->selected);
        EXPECT_FALSE(b->selected);
        EXPECT_EQ(a->GetStateAccent().r, 17) << "the bar takes the colour of the caption child";
        EXPECT_EQ(b->GetStateAccent().r, 17) << "and that of an icon-only segment its own text component";
        CoreManager::GetUIVars().Set("v"_intern, "y");
        group->SyncChildren();
        EXPECT_FALSE(a->selected);
        EXPECT_TRUE(b->selected);
    }

    TEST_F(UIWebTest, ASegmentOfAnIconAboveIsTheIconLeftFormAndSaysSo) {
        const auto compiled = Compile(R"(<div id="g" data-widget="segmented" data-bind="v"><button id="a" data-value="x" data-icon="Star" data-icon-position="above">A</button></div>)",
                                      "div { display: flex; height: 56px }");
        ASSERT_FALSE(compiled->deserializeErrors) << compiled->xml.c_str();
        EXPECT_EQ(compiled->IssuesMentioning("not supported on a <button> yet"), 1u);
        EXPECT_FALSE(compiled->Has("a", "iconPlacement"));
        EXPECT_NE(compiled->Find("aCaption"), pugi::xml_node());
    }

    TEST_F(UIWebTest, ACompiledSegmentedGroupPassesTheSizeMatrix) {
        const auto compiled = Compile(
            R"(<div id="g" data-widget="segmented" data-bind="v"><button data-value="x" data-icon="Star">One</button><button data-value="y">Two</button><button data-value="z" data-icon="Star"></button></div>)",
            "div { display: flex; gap: 4px; width: 90%; height: 56px } button { flex: 1; height: 56px; font-size: 20px }");
        ASSERT_FALSE(compiled->deserializeErrors) << compiled->xml.c_str();
        LaidOut web(compiled->content);
        UILayoutValidatorOptions options;
        options.minTouchSize = CoreManager::GetUIEnvironment().GetSettings().minTouchSize;
        const auto failures = ValidateOnMatrix(web.layout, options);
        EXPECT_TRUE(failures.empty()) << DescribeMatrixFailures(failures).c_str();
    }

    TEST_F(UIWebTest, AMediaFontSizeOfAnIconLeftButtonIsWrittenForItsCaption) {
        const auto compiled = Compile(R"(<button id="b" data-icon="Star" data-action="Go">Go</button><button id="c" data-action="Go">Go</button><button id="d" data-icon="Star"></button>)",
                                      "button { font-size: 24px; width: 140px; height: 56px } @media (orientation: portrait) { button { font-size: 18px } }");
        ASSERT_FALSE(compiled->deserializeErrors) << compiled->xml.c_str();
        EXPECT_FALSE(compiled->Has("b", "fontSize")) << "the caption has it";
        EXPECT_EQ(compiled->Attr("bCaption", "fontSize"), "24");
        EXPECT_EQ(compiled->Attr("c", "fontSize"), "24") << "a plain button keeps it";
        EXPECT_EQ(compiled->Attr("d", "fontSize"), "24") << "an icon-only button has no caption: it stays";
        ASSERT_EQ(compiled->content.variants.size(), 1u);
        const auto& overrides = compiled->content.variants[0].overrides;
        const auto find = [&](const char* element) -> const UIElementOverride* {
            for (const auto& entry : overrides) {
                if (entry.element == PoolString::Intern(element)) {
                    return &entry;
                }
            }
            return nullptr;
        };
        ASSERT_NE(find("bCaption"), nullptr) << compiled->xml.c_str();
        EXPECT_FLOAT_EQ(find("bCaption")->fontSize.value_or(0.0f), 18.0f);
        EXPECT_EQ(find("b"), nullptr) << "nothing of the button itself changes";
        ASSERT_NE(find("c"), nullptr);
        EXPECT_FLOAT_EQ(find("c")->fontSize.value_or(0.0f), 18.0f);
        EXPECT_EQ(compiled->report.issues.size(), 0u) << compiled->report.issues[0].message.c_str();
    }

    TEST_F(UIWebTest, TheIconButtonsInHtmlPassTheSizeMatrix) {
        const auto compiled = Compile(kIconButtonsHtml, kIconButtonsCss);
        LaidOut web(compiled->content);
        UILayoutValidatorOptions options;
        options.minTouchSize = CoreManager::GetUIEnvironment().GetSettings().minTouchSize;
        const auto failures = ValidateOnMatrix(web.layout, options);
        EXPECT_TRUE(failures.empty()) << DescribeMatrixFailures(failures).c_str();
    }

    TEST_F(UIWebTest, AnIconOnlyButtonThatIsTooSmallIsReportedByItsRect) {
        const auto compiled = Compile(kIconButtonsHtml, Format("{}#Only {{ width: 32px; height: 32px; }}", kIconButtonsCss));
        LaidOut web(compiled->content);
        UILayoutValidatorOptions options;
        options.minTouchSize = CoreManager::GetUIEnvironment().GetSettings().minTouchSize;
        const auto failures = ValidateOnMatrix(web.layout, options);
        EXPECT_FALSE(failures.empty()) << "the rect is the touch target, whatever the icon inside";
        for (const UIMatrixFailure& failure : failures) {
            for (const UILayoutIssue& issue : failure.issues) {
                EXPECT_EQ(issue.kind, UILayoutIssueKind::TouchTargetTooSmall) << DescribeMatrixFailures(failures).c_str();
                EXPECT_EQ(issue.element, "Only"_intern);
            }
        }
    }

    TEST_F(UIWebTest, TheIconAndTooltipAttributesOffAButtonAreReported) {
        const auto compiled = Compile(R"(<div id="d" data-icon="Settings" data-icon-position="above" title="Tip"></div><span id="l">Text</span><div id="t" data-widget="toggle" title="Tip">T</div>)",
                                      "#l { -be-icon-color: #fff; } #d { -be-icon-color: #fff; }");
        EXPECT_EQ(compiled->IssuesMentioning("data-icon only applies to a <button>"), 1u);
        EXPECT_EQ(compiled->IssuesMentioning("data-icon-position only applies to a <button>"), 1u);
        EXPECT_EQ(compiled->IssuesMentioning("title only applies to a <button>"), 1u) << "one message for the div and the toggle";
        EXPECT_EQ(compiled->IssuesMentioning("-be-icon-color applies to a button only"), 2u) << "one for the div and one for the span";
        for (const char* name : {"d", "l", "t"}) {
            for (const char* key : {"icon", "iconTint", "iconPlacement", "tooltip"}) {
                EXPECT_FALSE(compiled->Has(name, key)) << name << " " << key;
            }
        }
    }

    TEST_F(UIWebTest, ABadIconPositionAndAnIconColorWithoutAnIconAreReported) {
        const auto compiled =
            Compile(R"(<button id="a" data-icon="Settings" data-icon-position="under"></button><button id="b" data-icon-position="above">B</button><button id="c" data-icon="">C</button>)",
                    "#b { -be-icon-color: #fff } #c { -be-icon-color: #fff }");
        EXPECT_EQ(compiled->IssuesMentioning("data-icon-position=\"under\" is not supported"), 1u);
        EXPECT_EQ(compiled->IssuesMentioning("data-icon-position has no effect without data-icon"), 1u);
        EXPECT_EQ(compiled->IssuesMentioning("data-icon needs the name of a sprite"), 1u);
        EXPECT_EQ(compiled->ComponentAttr("aIcon", "UIImageComponent", "sprite"), "Settings");
        EXPECT_FALSE(compiled->Has("a", "iconPlacement")) << "the default is kept";
        EXPECT_TRUE(compiled->Find("bIcon").empty()) << "no icon, no child";
        EXPECT_TRUE(compiled->Find("cIcon").empty());
        EXPECT_EQ(compiled->IssuesMentioning("-be-icon-color has no effect on a button without data-icon"), 1u) << "one message for both buttons";
        EXPECT_FALSE(compiled->Has("b", "iconTint"));
        EXPECT_FALSE(compiled->Has("c", "iconTint"));
        EXPECT_EQ(compiled->report.issues.size(), 4u);
    }

    TEST_F(UIWebTest, AButtonStateRuleWithAGradientSetsTheStateColorAndReportsTheEnd) {
        const auto compiled =
            Compile(R"(<button id="b" data-action="Go">Go</button>)", "button { background: linear-gradient(#202020, #101010) } button:hover { background: linear-gradient(#303030, #202020) } "
                                                                      "button:active { background: linear-gradient(#050505, #000000) }");
        EXPECT_EQ(compiled->Attr("b", "color"), "32,32,32,255");
        EXPECT_EQ(compiled->Attr("b", "gradientColor"), "16,16,16,255");
        EXPECT_EQ(compiled->Attr("b", "hoverColor"), "48,48,48,255");
        EXPECT_EQ(compiled->Attr("b", "pressedColor"), "5,5,5,255");
        EXPECT_EQ(compiled->IssuesMentioning("the far end of a state gradient is derived from its start color"), 1u) << "once, for both states";
        EXPECT_EQ(compiled->report.issues.size(), 1u);
        EXPECT_EQ(Require(compiled->Element("b")).box.gradientColor.r, 16) << "the box of the base look, the state shifts come from the start color";
    }

    TEST_F(UIWebTest, ABoxPropertyInAStateRuleIsReported) {
        const auto compiled =
            Compile(R"(<button id="b" data-action="Go">Go</button>)",
                    "button { border: 2px solid red; box-shadow: 0 0 4px red; border-radius: 6px } button:hover { border-color: blue; box-shadow: 0 0 8px blue; border-radius: 12px }");
        EXPECT_EQ(compiled->IssuesMentioning("'borderColor' of a <button>"), 1u);
        EXPECT_EQ(compiled->IssuesMentioning("'shadow' of a <button>"), 1u);
        EXPECT_EQ(compiled->IssuesMentioning("'cornerRadius' of a <button>"), 1u);
        EXPECT_FALSE(compiled->Has("b", "hoverColor"));
        EXPECT_EQ(compiled->Attr("b", "borderColor"), "255,0,0,255") << "the base look is kept";
        EXPECT_EQ(compiled->Attr("b", "cornerRadius"), "6");
    }

    TEST_F(UIWebTest, ABadBoxValueIsReportedOnceWithItsLineAndLeavesTheDefault) {
        const auto compiled = Compile(
            R"(<div id="a" class="x"></div><div id="b" class="x"></div>)",
            ".x { border: 2px dashed red;\n  box-shadow: inset 0 0 4px red;\n  border-radius: 50%;\n  background: linear-gradient(red, green, blue);\n  -be-shape: oval;\n  -be-highlight: nope }\n");
        EXPECT_EQ(compiled->IssuesMentioning("'border: 2px dashed red'"), 1u);
        EXPECT_EQ(compiled->IssuesMentioning("'box-shadow: inset 0 0 4px red'"), 1u);
        EXPECT_EQ(compiled->IssuesMentioning("'border-radius: 50%'"), 1u);
        EXPECT_EQ(compiled->IssuesMentioning("'background: linear-gradient(red, green, blue)'"), 1u);
        EXPECT_EQ(compiled->IssuesMentioning("'-be-shape: oval'"), 1u);
        EXPECT_EQ(compiled->IssuesMentioning("'-be-highlight: nope'"), 1u);
        EXPECT_EQ(compiled->report.declarationsUnsupported, 6u);
        for (const UIWebIssue& issue : compiled->report.issues) {
            if (issue.message.find("'box-shadow") != String::npos) {
                EXPECT_EQ(issue.line, 2u);
            } else if (issue.message.find("'border-radius") != String::npos) {
                EXPECT_EQ(issue.line, 3u);
            }
        }
        EXPECT_FALSE(HasBoxAttribute(*compiled, "a"));
        EXPECT_FALSE(compiled->Has("a", "color"));
        EXPECT_TRUE(BoxOf(*compiled, "b") == UIBoxStyle{});
    }

    TEST_F(UIWebTest, AThirdShadowLayerAndABorderWithoutAColorAreReported) {
        const auto compiled = Compile(R"(<div id="a"></div><div id="b"></div>)", "#a { box-shadow: 0 0 1px red, 0 1px 2px green, 0 2px 3px blue } #b { border-width: 2px }");
        EXPECT_EQ(compiled->IssuesMentioning("box-shadow holds at most 2 layers"), 1u);
        EXPECT_EQ(compiled->IssuesMentioning("a border needs a color"), 1u);
        EXPECT_EQ(compiled->Attr("a", "glow"), "0,0,1,0,#FF0000FF");
        EXPECT_EQ(compiled->Attr("a", "shadow"), "0,1,2,0,#008000FF");
        EXPECT_FALSE(HasBoxAttribute(*compiled, "b"));
    }

    TEST_F(UIWebTest, ABoxEffectAloneDoesNotTakeClicksAndAGradientPlateDoes) {
        const auto compiled = Compile(R"(<div id="shadow"></div><div id="border"></div><div id="radius"></div><div id="gradient"></div><div id="clear"></div><div id="faint"></div>)", R"(
#shadow   { box-shadow: 0 0 4px red }
#border   { border: 1px solid red }
#radius   { border-radius: 8px }
#gradient { background: linear-gradient(red, blue) }
#clear    { background: linear-gradient(transparent, blue) }
#faint    { background: linear-gradient(red, transparent) }
)");
        for (const char* name : {"shadow", "border", "radius"}) {
            EXPECT_FALSE(compiled->Has(name, "blocksInput")) << name;
        }
        EXPECT_EQ(compiled->Attr("gradient", "blocksInput"), "true");
        EXPECT_EQ(compiled->Attr("faint", "blocksInput"), "true");
        EXPECT_FALSE(compiled->Has("clear", "blocksInput")) << "only a visible start color makes a plate";
        EXPECT_EQ(compiled->Attr("clear", "gradientColor"), "0,0,255,255");
    }

    TEST_F(UIWebTest, AMediaBlockCannotChangeTheBox) {
        const auto compiled = Compile(R"(<div id="a"></div>)", "#a { width: 10px; border-radius: 4px } @media (max-width: 500px) { #a { border-radius: 12px; width: 5px } }");
        EXPECT_EQ(compiled->content.variants.size(), 1u) << "the width still becomes a variant";
        EXPECT_EQ(compiled->IssuesMentioning("@media changes 'cornerRadius'"), 1u);
    }

    TEST_F(UIWebTest, ARoundedGradientCardIsDrawnAsOneGeometryCall) {
        const auto compiled = Compile(R"(<div id="card"></div>)", "#card { left: 0px; top: 0px; width: 100px; height: 40px; border-radius: 10px; background: linear-gradient(#ff0000, #0000ff) }");
        ASSERT_FALSE(compiled->deserializeErrors);
        UIElement* card = compiled->Element("card");
        ASSERT_NE(card, nullptr);
        card->rect = {0.0f, 0.0f, 100.0f, 40.0f};
        RecordingRenderer renderer;
        card->DrawSelf(renderer);
        ASSERT_EQ(renderer.calls.size(), 1u);
        EXPECT_EQ(At(renderer.calls, 0).kind, DrawKind::Geometry);

        const auto flat = Compile(R"(<div id="card"></div>)", "#card { width: 100px; height: 40px; background: #ff0000 }");
        UIElement* plain = flat->Element("card");
        ASSERT_NE(plain, nullptr);
        plain->rect = {0.0f, 0.0f, 100.0f, 40.0f};
        renderer.ClearCalls();
        plain->DrawSelf(renderer);
        ASSERT_EQ(renderer.calls.size(), 1u);
        EXPECT_EQ(At(renderer.calls, 0).kind, DrawKind::Rect) << "no box property: one plain rect";
    }

    // ---- variants from @media ------------------------------------------------------------------------------------------------

    TEST_F(UIWebTest, AMediaBlockBecomesOnlyWhatItChanged) {
        const auto compiled = Compile(R"(<div id="a"></div><div></div>)", "div { width: 100px; height: 50px; left: 5px }\n"
                                                                          "@media (max-width: 600px) { #a { width: 80% } div { display: none } }\n");
        ASSERT_EQ(compiled->content.variants.size(), 1u);
        const UIVariant& variant = compiled->content.variants[0];
        EXPECT_EQ(variant.when.maxWidth, 600.0f);
        ASSERT_EQ(variant.overrides.size(), 2u);
        EXPECT_EQ(variant.overrides[0].element.ToStringView(), "a");
        ASSERT_TRUE(variant.overrides[0].width);
        EXPECT_EQ(variant.overrides[0].width->unit, UIUnit::Percent);
        EXPECT_EQ(variant.overrides[0].visible, Optional<bool>(false));
        EXPECT_FALSE(variant.overrides[0].height) << "unchanged properties are not overridden";
        // The second div has no id: the compile names it so that the variant can find it
        EXPECT_FALSE(variant.overrides[1].element.ToStringView().empty());
        EXPECT_TRUE(compiled->Find(variant.overrides[1].element.CStr()));
    }

    TEST_F(UIWebTest, AMediaBlockCanUndoWhatTheBaseDid) {
        const auto compiled = Compile(R"(<div id="a"></div>)", "#a { display: none; width: 10px; height: 10px } @media (min-width: 800px) { #a { display: block } }");
        ASSERT_EQ(compiled->content.variants.size(), 1u);
        EXPECT_EQ(compiled->content.variants[0].overrides.at(0).visible, Optional<bool>(true));
        // The base screen has it hidden; wide enough (in canvas units: the scale is kept at 0.7 or more, so 480 px are 685 units), the variant shows it
        LaidOut web(compiled->content);
        web.At(480.0f, 270.0f);
        EXPECT_TRUE(Require(web.Find("a")).rect.IsEmpty());
        web.At(1920.0f, 1080.0f);
        EXPECT_FALSE(Require(web.Find("a")).rect.IsEmpty());
    }

    TEST_F(UIWebTest, AQueryListMakesOneVariantForEachAlternative) {
        const auto compiled = Compile(R"(<div id="a"></div>)", "@media (orientation: portrait), (max-width: 500px) { #a { width: 50% } }");
        EXPECT_EQ(compiled->content.variants.size(), 2u);
        EXPECT_EQ(compiled->report.variants, 2u);
    }

    TEST_F(UIWebTest, AMediaBlockCannotChangeWhatAVariantCannot) {
        const auto compiled = Compile(R"(<div id="a"></div>)", "@media (max-width: 500px) { #a { display: flex; width: 5px } }");
        EXPECT_EQ(compiled->content.variants.size(), 1u) << "the width still becomes a variant";
        EXPECT_EQ(compiled->IssuesMentioning("@media changes 'layout'"), 1u);
    }

    // ---- what is reported ----------------------------------------------------------------------------------------------------

    TEST_F(UIWebTest, UnsupportedPropertiesValuesAndTagsAreReported) {
        const auto compiled = Compile("<table id=\"t\"></table>\n<div id=\"a\"></div>", "#a { z-index: 5;\n  width: 2em;\n  justify-content: center; }\n"
                                                                                        "#a { cursor: pointer; position: absolute; box-sizing: border-box; width: 10px }\n");
        EXPECT_EQ(compiled->IssuesMentioning("property 'z-index' is not supported"), 1u);
        EXPECT_EQ(compiled->IssuesMentioning("'width: 2em'"), 1u);
        EXPECT_EQ(compiled->IssuesMentioning("property 'justify-content'"), 1u);
        EXPECT_EQ(compiled->IssuesMentioning("<table> is not supported"), 1u);
        EXPECT_EQ(compiled->report.declarationsUnsupported, 3u);
        EXPECT_EQ(compiled->report.issues.size(), 4u) << "cursor, position: absolute and box-sizing mean nothing here and are not defects";
        EXPECT_EQ(compiled->Attr("a", "width"), "10");
        // The line of the declaration is the line of the style text, counted from the <style> tag
        for (const UIWebIssue& issue : compiled->report.issues) {
            if (issue.message.find("z-index") != String::npos) {
                EXPECT_EQ(issue.line, 1u);
                EXPECT_EQ(issue.source, "css");
            } else if (issue.message.find("2em") != String::npos) {
                EXPECT_EQ(issue.line, 2u);
            }
        }
    }

    TEST_F(UIWebTest, AnIssueIsReportedOnceWhateverNumberOfElementsItTouches) {
        const auto compiled = Compile(R"(<div class="x"></div><div class="x"></div><div class="x"></div>)", ".x { z-index: 2; margin: 3px }");
        EXPECT_EQ(compiled->IssuesMentioning("z-index"), 1u);
        EXPECT_EQ(compiled->IssuesMentioning("margin only applies"), 1u);
    }

    TEST_F(UIWebTest, TextBesideElementsIsReported) {
        const auto compiled = Compile(R"(<div id="a">loose <span>kept</span></div>)");
        EXPECT_EQ(compiled->IssuesMentioning("text next to other elements"), 0u) << "inline text with inline elements is one label";
        EXPECT_EQ(compiled->Find("a").attribute("type").as_string(), String("UIElement"));
        EXPECT_FALSE(compiled->Component("a", "UITextComponent").empty());
        const auto mixed = Compile(R"(<div id="a">loose <div id="b"></div></div>)");
        EXPECT_EQ(mixed->IssuesMentioning("text next to other elements"), 1u);
        EXPECT_TRUE(mixed->Find("b"));
    }

    TEST_F(UIWebTest, DuplicateIdsAreReported) {
        const auto compiled = Compile(R"(<div id="a"></div><div id="a"></div>)");
        EXPECT_EQ(compiled->IssuesMentioning("used twice"), 1u);
    }

    TEST_F(UIWebTest, StyleSheetsAreReadThroughTheLoader) {
        UIWebReport report;
        Vector<String> asked;
        const String html = R"(<link rel="stylesheet" href="a.css"><link rel="stylesheet" href="missing.css"><div id="x" class="k"></div><style>.k { height: 9px }</style>)";
        const String xml = UIWebCompiler::Compile(
            html,
            [&](StringView href) -> Optional<String> {
                asked.push_back(String(href));
                if (href == "a.css") {
                    return String(".k { width: 7px; height: 1px }");
                }
                return std::nullopt;
            },
            report);
        ASSERT_EQ(asked.size(), 2u);
        pugi::xml_document document;
        ASSERT_TRUE(document.load_string(xml.c_str()));
        const pugi::xml_node element = document.document_element().child("elements").child("element");
        EXPECT_EQ(String(element.attribute("width").as_string()), "7");
        EXPECT_EQ(String(element.attribute("height").as_string()), "9") << "the <style> after the <link> comes later in the cascade";
        ASSERT_EQ(report.issues.size(), 1u);
        EXPECT_EQ(report.issues[0].source, "html");
        EXPECT_TRUE(report.issues[0].message.find("missing.css") != String::npos);
    }

    // ---- as a resource -------------------------------------------------------------------------------------------------------

    TEST_F(UIWebTest, ADocumentInHtmlLoadsThroughTheResourceManagerAndBuildsTheSameElements) {
        const TestTempFolder temp("BagiEngineUIWebTest");
        const ScopedContentMount mount(temp.Root());
        temp.Write("hud.css", kHudCss);
        const String path = temp.Write("hud.ui.html", Format("<link rel=\"stylesheet\" href=\"hud.css\">{}", kHudHtml));

        auto handle = CoreManager::GetResourceManager().Load<UIDocument>(path);
        ASSERT_TRUE(handle);
        ASSERT_EQ(handle->GetState(), ResourceState::Loaded);

        UIScreenContent content;
        EXPECT_TRUE(handle->Instantiate(content));
        const UIScreenContent expected = ReadXml(kHudXml);
        ExpectSameElements(expected.elements, content.elements);
        EXPECT_TRUE(expected.variants == content.variants);
    }

    TEST_F(UIWebTest, ALinkedSheetMayClimbWithDotsButNotOutOfItsMountedFolder) {
        const TestTempFolder temp("BagiEngineUIWebTest");
        const Path mounted = Path(temp.PathOf("mounted"));
        const auto write = [](const Path& file, StringView link) { WriteFile(file, Format("<link rel=\"stylesheet\" href=\"{}\"><div id=\"Box\"></div>", link)); };
        WriteFile(mounted / "common.css", "#Box { width: 8px; height: 8px; background: #112233; }");
        write(mounted / "ui" / "inside.ui.html", "../common.css");
        // Beside the mounted folder, and a real file for the document that has no folder
        const Path outside = Path(temp.PathOf("outside-the-mount.css"));
        WriteFile(outside, "#Box { width: 8px; height: 8px; background: #445566; }");
        write(mounted / "climbs.ui.html", "../outside-the-mount.css");
        write(Path(temp.PathOf("bare.ui.html")), outside.View());

        const PoolString mount = "uiwebmount"_intern;
        ASSERT_TRUE(CoreManager::GetFileSystem().Mount(mount, mounted));
        const auto boxColor = [](StringView path) {
            auto handle = CoreManager::GetResourceManager().Load<UIDocument>(path);
            UIScreenContent content;
            if (!handle || !handle->Instantiate(content) || content.elements.empty()) {
                ADD_FAILURE() << "no document at " << String(path).c_str();
                return Color{};
            }
            return Color(content.elements.front()->color);
        };

        EXPECT_TRUE(ColorsEqual(boxColor("uiwebmount/ui/inside.ui.html"), Color{0x11, 0x22, 0x33, 255}));
        EXPECT_FALSE(ColorsEqual(boxColor("uiwebmount/climbs.ui.html"), Color{0x44, 0x55, 0x66, 255}));
        {
            const ScopedCurrentDirectory enter(Path(temp.PathOf(".")));
            EXPECT_FALSE(ColorsEqual(boxColor("bare.ui.html"), Color{0x44, 0x55, 0x66, 255}));
        }
        CoreManager::GetFileSystem().Unmount(mount);
    }

    TEST_F(UIWebTest, AMissingHtmlFileFails) {
        auto handle = CoreManager::GetResourceManager().Load<UIDocument>("no/such/file.ui.html");
        EXPECT_FALSE(handle && handle->GetState() == ResourceState::Loaded);
    }

    // ---- theme tokens: var(--name) ---------------------------------------------------------------------------------------------

    namespace {

        /// Two themes of the tokens the tests below use; the second one leaves `line` to the default theme
        void FillThemes(UIThemes& themes) {
            const PoolString light = "light"_intern;
            const PoolString dark = "dark"_intern;
            themes.Set(light, "panel", Color{240, 240, 230, 255});
            themes.Set(light, "line", Color{10, 20, 30, 255});
            themes.Set(light, "accent", Color{40, 90, 60, 255});
            themes.Set(light, "shade", Color{0, 0, 0, 120});
            themes.Set(dark, "panel", Color{30, 32, 40, 255});
            themes.Set(dark, "accent", Color{200, 180, 40, 255});
            themes.Set(dark, "shade", Color{0, 0, 0, 220});
            themes.SetDefaultTheme(light);
        }

        constexpr const char* kTokenMenuCss = R"(
#Column { anchor: center; display: flex; flex-direction: column; align-items: stretch; gap: 16px; width: 90%; max-width: 320px; height: 232px; }
#Title  { height: 88px; font-size: 56px; text-align: center; vertical-align: middle; }
button  { height: 56px; font-size: 28px; }
#Play   { background: var(--play); }
#Quit   { background: var(--quit); }
)";

        constexpr const char* kTokenMenuXml = R"(<ui><elements>
  <element type="UIStack" name="Column" anchor="Center" width="90%" maxWidth="320" height="232" direction="Vertical" spacing="16" crossAlign="Stretch">
    <children>
      <element type="UIElement" name="Title" height="88" fontSize="56">
        <components>
          <component type="UITextComponent" text="Match 3" align="Center" verticalAlign="Center"/>
        </components>
      </element>
      <element type="UIElement" name="Play" height="56" fontSize="28" color="@play">
        <components><component type="UITextComponent" text="Play" align="Center" verticalAlign="Center" wrap="false"/><component type="UIInputClicker" action="GamePlay"/></components>
      </element>
      <element type="UIElement" name="Quit" height="56" fontSize="28" color="@quit">
        <components><component type="UITextComponent" text="Quit" align="Center" verticalAlign="Center" wrap="false"/><component type="UIInputClicker" action="GameQuit"/></components>
      </element>
    </children>
  </element>
</elements></ui>)";

    }  // namespace

    TEST_F(UIWebTest, AVarOfAColorPropertyBecomesATokenAndEveryFormOfItCompilesLikeTheLiteral) {
        const auto compiled = Compile(R"(
<div id="card"></div>
<div id="grad"></div>
<div id="glow"></div>
<span id="text">Hi</span>
<div id="bar" data-widget="progress"></div>
<div id="knob" data-widget="slider"></div>
<button id="icon" data-action="Go" data-icon="Star">Go</button>)",
                                      R"(
#card { width: 100px; height: 40px; background: var(--panel); border: 2px solid var(--line); box-shadow: 0 2px 4px var(--shade); -be-highlight: var(--accent); }
#grad { width: 100px; height: 40px; background: linear-gradient(to right, var(--panel), var(--accent)); }
#glow { width: 100px; height: 40px; box-shadow: 0 0 6px var(--accent), 1px 2px var(--shade); }
#text { width: 100px; height: 40px; color: var(--line); text-shadow: 1px 1px var(--shade); -be-text-outline: 2px var(--accent); }
#bar  { width: 100px; height: 20px; -be-track-color: var(--panel); -be-fill-color: var(--accent); }
#knob { width: 100px; height: 20px; -be-thumb-color: var(--line); }
#icon { width: 100px; height: 40px; -be-icon-color: var(--accent); }
)");
        ASSERT_FALSE(compiled->deserializeErrors) << compiled->xml.c_str();
        EXPECT_TRUE(compiled->report.issues.empty()) << compiled->report.issues[0].message.c_str() << " / " << compiled->xml.c_str();

        EXPECT_EQ(compiled->Attr("card", "color"), "@panel");
        EXPECT_EQ(compiled->Attr("card", "borderColor"), "@line");
        EXPECT_EQ(compiled->Attr("card", "borderWidth"), "2");
        EXPECT_EQ(compiled->Attr("card", "shadow"), "0,2,4,0,@shade");
        EXPECT_EQ(compiled->Attr("card", "highlight"), "@accent");
        EXPECT_EQ(compiled->Attr("grad", "color"), "@panel");
        EXPECT_EQ(compiled->Attr("grad", "gradientColor"), "@accent");
        EXPECT_EQ(compiled->Attr("grad", "gradientDirection"), "Horizontal");
        EXPECT_EQ(compiled->Attr("glow", "glow"), "0,0,6,0,@accent");
        EXPECT_EQ(compiled->Attr("glow", "shadow"), "1,2,0,0,@shade");
        EXPECT_EQ(compiled->ComponentAttr("text", "UITextComponent", "textColor"), "@line");
        EXPECT_EQ(compiled->ComponentAttr("text", "UITextComponent", "textShadow"), "1,1,@shade");
        EXPECT_EQ(compiled->ComponentAttr("text", "UITextComponent", "textOutline"), "2,@accent");
        EXPECT_EQ(compiled->Attr("bar", "trackColor"), "@panel");
        EXPECT_EQ(compiled->Attr("bar", "fillColor"), "@accent");
        EXPECT_EQ(compiled->ComponentAttr("knob", "UISliderComponent", "thumbColor"), "@line");
        EXPECT_EQ(compiled->ComponentAttr("iconIcon", "UIImageComponent", "tint"), "@accent");

        const auto* card = compiled->Element("card");
        ASSERT_NE(card, nullptr);
        EXPECT_EQ(card->color.token.ToStringView(), "panel");
        const auto* label = Require(compiled->Element("text")).GetComponent<UITextComponent>();
        ASSERT_NE(label, nullptr);
        EXPECT_EQ(label->textColor.token.ToStringView(), "line");
        EXPECT_EQ(label->textEffects.shadowColor.token.ToStringView(), "shade");
    }

    TEST_F(UIWebTest, AVarIsAlsoWrittenWithSpacesAndInTheCaseOfTheFunctionName) {
        using UIWebText::ParseColor;
        for (const char* text : {"var(--panel)", "  VAR( --panel )  ", "var(  --panel)"}) {
            const auto color = ParseColor(text);
            ASSERT_TRUE(color) << text;
            EXPECT_TRUE(color->HasToken()) << text;
            EXPECT_EQ(color->token.ToStringView(), "panel") << text;
            EXPECT_EQ(color->a, 0) << text;
            EXPECT_EQ(UIText::FormatColorRef(*color), "@panel") << text;
        }
        EXPECT_FALSE(ParseColor("#fff")->HasToken());
        EXPECT_EQ(UIText::FormatColorRef(*ParseColor("#102030")), "16,32,48,255");
        // The name keeps its case: a token is not a keyword
        EXPECT_EQ(ParseColor("var(--Panel_2)")->token.ToStringView(), "Panel_2");
        for (const char* text : {"var(--panel, red)", "var(panel)", "var(--)", "var(--1a)", "var()", "var(--a b)", "var(--panel", "vary(--panel)", "env(--panel)", "calc(--panel)"}) {
            EXPECT_FALSE(ParseColor(text)) << text;
        }
    }

    TEST_F(UIWebTest, AStateRuleOfAButtonTakesATokenAndAnEqualTokenIsNoChange) {
        const auto compiled = Compile(R"(<button id="b" data-action="Go">Go</button><button id="same" data-action="Go">Same</button>)",
                                      R"(
button { background: var(--panel); }
button:hover { background: var(--accent); }
button:active { background: var(--line); }
button:disabled { background: var(--shade); }
button:checked { background: var(--panel); }
#same:hover { background: var(--panel); }
)");
        ASSERT_FALSE(compiled->deserializeErrors) << compiled->xml.c_str();
        EXPECT_TRUE(compiled->report.issues.empty()) << compiled->report.issues[0].message.c_str();
        EXPECT_EQ(compiled->Attr("b", "color"), "@panel");
        EXPECT_EQ(compiled->Attr("b", "hoverColor"), "@accent");
        EXPECT_EQ(compiled->Attr("b", "pressedColor"), "@line");
        EXPECT_EQ(compiled->Attr("b", "disabledColor"), "@shade");
        EXPECT_FALSE(compiled->Has("b", "selectedColor")) << "the same token as the base is no change, as an equal literal is none";
        EXPECT_FALSE(compiled->Has("same", "hoverColor"));
    }

    TEST_F(UIWebTest, ATokenFillIsAFillAndTransparentIsNot) {
        const auto compiled = Compile(R"(<div id="a"></div><div id="b"></div><div id="c"></div>)",
                                      "#a { width: 10px; height: 10px; background: var(--panel); } #b { width: 10px; height: 10px; background: transparent; }"
                                      "#c { width: 10px; height: 10px; background: linear-gradient(var(--panel), transparent); }");
        EXPECT_EQ(compiled->Attr("a", "color"), "@panel");
        EXPECT_FALSE(compiled->Has("b", "color"));
        EXPECT_EQ(compiled->Attr("c", "color"), "@panel");
        EXPECT_EQ(compiled->Attr("c", "gradientColor"), "0,0,0,0");
    }

    TEST_F(UIWebTest, AVarThatIsNotUnderstoodIsReportedWithItsLineAndLeavesTheDefault) {
        const auto compiled = Compile(R"(<div id="a"></div>)", "#a { width: 10px; height: 10px;\n"
                                                               "  background: var(--panel, red);\n"
                                                               "  border: 1px solid var(panel);\n"
                                                               "  --panel: #fff;\n"
                                                               "  width: var(--w); }\n"
                                                               "#a { color: var(--bad name); }\n");
        EXPECT_EQ(compiled->IssuesMentioning("'background: var(--panel, red)': var() is read only as var(--name)"), 1u);
        EXPECT_EQ(compiled->IssuesMentioning("'border: 1px solid var(panel)'"), 1u);
        EXPECT_EQ(compiled->IssuesMentioning("property '--panel' is not supported"), 1u) << "a custom property is no definition: the tokens are the engine's table";
        EXPECT_EQ(compiled->IssuesMentioning("'width: var(--w)': var() is read only"), 1u) << "a var() of a length is not a token";
        EXPECT_EQ(compiled->IssuesMentioning("'color: var(--bad name)'"), 1u);
        EXPECT_EQ(compiled->report.issues.size(), 5u);
        EXPECT_EQ(compiled->report.declarationsUnsupported, 5u);
        for (const UIWebIssue& issue : compiled->report.issues) {
            EXPECT_EQ(issue.source, "css");
            EXPECT_GE(issue.line, 1u) << issue.message.c_str();
        }
        EXPECT_FALSE(compiled->Has("a", "color")) << "nothing written for the rejected values";
        EXPECT_FALSE(compiled->Has("a", "borderColor"));
        EXPECT_EQ(compiled->Attr("a", "width"), "10") << "a rejected width leaves the earlier one";
    }

    TEST_F(UIWebTest, AVarInAStyleAttributeCompilesAndInAMediaBlockIsAnOverride) {
        const auto inlineStyle = Compile(R"HTML(<div id="a" style="width: 10px; height: 10px; background: var(--panel)"></div>)HTML");
        EXPECT_EQ(inlineStyle->Attr("a", "color"), "@panel");
        EXPECT_TRUE(inlineStyle->report.issues.empty());
        const auto media = Compile(R"(<div id="a"></div>)", "#a { width: 10px; height: 10px; background: var(--panel); } @media (orientation: portrait) { #a { background: var(--accent); } }");
        ASSERT_EQ(media->content.variants.size(), 1u);
        EXPECT_EQ(Require(media->content.variants[0].overrides.at(0).paint.color).token.ToStringView(), "accent");
    }

    TEST_F(UIWebTest, TheMenuWrittenWithTokensCompilesToTheMenuWithTokensAndFollowsTheTheme) {
        UIThemes& themes = CoreManager::GetUIThemes();
        themes.Set("light"_intern, "play", Color{40, 90, 60, 255});
        themes.Set("light"_intern, "quit", Color{90, 50, 50, 255});
        themes.Set("dark"_intern, "play", Color{20, 160, 90, 255});
        themes.Set("dark"_intern, "quit", Color{160, 40, 60, 255});
        themes.SetDefaultTheme("light"_intern);

        const auto compiled = Compile(kMenuHtml, kTokenMenuCss);
        ASSERT_FALSE(compiled->deserializeErrors) << compiled->xml.c_str();
        EXPECT_FALSE(compiled->report.HasIssues()) << compiled->report.issues[0].message.c_str() << " / " << compiled->xml.c_str();

        const UIScreenContent tokens = ReadXml(kTokenMenuXml);
        ExpectSameElementsAsCompiled(tokens.elements, compiled->content.elements);
        LaidOut web(compiled->content);
        LaidOut literal(ReadXml(kMenuXml));
        web.At(1280.0f, 720.0f);
        literal.At(1280.0f, 720.0f);
        for (const char* name : {"Column", "Title", "Play", "Quit"}) {
            ExpectSameRect(literal.Find(name), web.Find(name), name);
        }

        UIElement* play = compiled->Element("Play");
        ASSERT_NE(play, nullptr);
        play->ResolveTheme(themes);
        EXPECT_TRUE(ColorsEqual(play->color, Color{40, 90, 60, 255}));
        ASSERT_TRUE(themes.SetTheme("dark"_intern));
        play->ResolveTheme(themes);
        EXPECT_TRUE(ColorsEqual(play->color, Color{20, 160, 90, 255}));
        EXPECT_EQ(play->color.token.ToStringView(), "play");
        UIElement* quit = compiled->Element("Quit");
        ASSERT_NE(quit, nullptr);
        quit->ResolveTheme(themes);
        EXPECT_TRUE(ColorsEqual(quit->color, Color{160, 40, 60, 255}));
        EXPECT_TRUE(themes.GetMissing().empty());
    }

    TEST_F(UIWebTest, ACardWithTokensIsDrawnInTheColorsOfTheThemeAndTheOtherOnesAfterASwitch) {
        UIThemes& themes = CoreManager::GetUIThemes();
        FillThemes(themes);
        const auto compiled = Compile(R"(<div id="card"></div>)", "#card { width: 100px; height: 40px; background: var(--panel); }");
        ASSERT_FALSE(compiled->deserializeErrors);
        UIElement* card = compiled->Element("card");
        ASSERT_NE(card, nullptr);
        card->rect = {0.0f, 0.0f, 100.0f, 40.0f};
        RecordingRenderer renderer;

        const auto drawn = [&] {
            renderer.ClearCalls();
            card->ResolveTheme(themes);
            card->DrawSelf(renderer);
            return renderer.calls.empty() ? Color{} : At(renderer.calls, 0).color;
        };
        EXPECT_TRUE(ColorsEqual(drawn(), Color{240, 240, 230, 255}));
        ASSERT_TRUE(themes.SetTheme("dark"_intern));
        EXPECT_TRUE(ColorsEqual(drawn(), Color{30, 32, 40, 255}));
        EXPECT_TRUE(themes.GetMissing().empty());

        const auto ghost = Compile(R"(<div id="ghost"></div>)", "#ghost { width: 10px; height: 10px; background: var(--nowhere); }");
        UIElement* element = ghost->Element("ghost");
        ASSERT_NE(element, nullptr);
        element->rect = {0.0f, 0.0f, 10.0f, 10.0f};
        element->ResolveTheme(themes);
        EXPECT_TRUE(ColorsEqual(element->color, kMissingTokenColor));
        ASSERT_EQ(themes.GetMissing().size(), 1u);
        EXPECT_EQ(themes.GetMissing()[0].ToStringView(), "nowhere");
    }

    // ---- limits: a file is content, and content can be made as large, as deep and as odd as one likes ---------------------------------------

    namespace {

        class Stopwatch {
        public:
            [[nodiscard]] double Seconds() const {
                return std::chrono::duration<double>(std::chrono::steady_clock::now() - _start).count();
            }

        private:
            std::chrono::steady_clock::time_point _start = std::chrono::steady_clock::now();
        };

        /// The XML and the report of a document whose style sheet is the linked file `a.css` (a sheet too large for a <style> element: that is part of the document)
        struct CompiledWithSheet {
            String xml;
            UIWebReport report;
        };

        CompiledWithSheet CompileWithSheet(const String& html, const String& css) {
            CompiledWithSheet result;
            const String source = Format("<link rel=\"stylesheet\" href=\"a.css\">{}", html);
            const UIWebCompiler::StylesheetLoader loader = [&css](StringView) { return Optional<String>(String(css.data(), css.size())); };
            result.xml = UIWebCompiler::Compile(source, loader, result.report);
            return result;
        }

        String Repeat(const String& unit, size_t count) {
            String text;
            text.reserve(unit.size() * count);
            for (size_t i = 0; i < count; ++i) {
                text += unit;
            }
            return text;
        }

        /// The shape the cascade budget is for: elements nested to the depth limit, each with a long `class` attribute, and rules of long descendant selectors whose
        /// leftmost part never matches, so every selector walks the whole chain of ancestors
        struct HostileCascade {
            String html;
            String css;
        };

        HostileCascade MakeHostileCascade() {
            constexpr size_t kElements = 2000;
            constexpr size_t kClassWords = 100;
            constexpr size_t kSelectorsPerRule = 8;  // 32 selectors of 16 parts in each of 1024 rules would pass the 1 MiB of a sheet
            String classes = "w1";
            for (size_t i = 2; i <= kClassWords; ++i) {
                AppendFormat(classes, " w{}", i);
            }
            const String open = Format("<div class=\"{}\">", classes.c_str());
            HostileCascade hostile;
            for (size_t i = 0; i < kElements; i += UIHtmlParser::kMaxDepth) {
                const size_t depth = std::min(UIHtmlParser::kMaxDepth, kElements - i);
                hostile.html += Format("{}{}", Repeat(open, depth), Repeat("</div>", depth));
            }
            const String selector = Format(".never {}", Repeat(".w100 ", UICssParser::kMaxSelectorParts - 2) + ".w100");
            String rule = selector;
            for (size_t i = 1; i < kSelectorsPerRule; ++i) {
                AppendFormat(rule, ", {}", selector.c_str());
            }
            hostile.css = Repeat(Format("{} {{ width: 1px; }}\n", rule.c_str()), UICssParser::kMaxRules);
            return hostile;
        }

        /// Elements with no `;` and no end: text an entity search or an at-rule search must not read again from every start
        String MakeAmpersandDocument() {
            return Format("<p>{}</p>", String(UIHtmlParser::kMaxDocumentBytes - 16, '&'));
        }

        String MakeAtRuleSheet() {
            constexpr StringView kAtRule = "@a{}";
            return Repeat(String(kAtRule), UICssParser::kMaxSheetBytes / kAtRule.size());
        }

        /// Ten nested elements that each take every declaration of the sheet, and thousands of children under the innermost that would inherit all of them
        HostileCascade MakeNestedHostileCascade() {
            constexpr size_t kLevels = 10;
            constexpr size_t kChildren = 8000;
            const String rule = Format("div {{ {}}}\n", Repeat("color: red; ", UICssParser::kMaxDeclarationsPerRule).c_str());
            HostileCascade hostile;
            hostile.html = Format("{}{}{}", Repeat("<div>", kLevels).c_str(), Repeat("<div></div>", kChildren).c_str(), Repeat("</div>", kLevels).c_str());
            hostile.css = Repeat(rule, UICssParser::kMaxDeclarations / UICssParser::kMaxDeclarationsPerRule);
            return hostile;
        }

        bool Mentions(const UIWebReport& report, const char* text) {
            return CountIssuesMentioning(report, text) > 0;
        }

        size_t CountWorkSpentEntries(const UIWebReport& report) {
            size_t entries = 0;
            for (const UIWebIssue& issue : report.issues) {
                entries += issue.message.find("too large for this document") != String::npos ? 1 : 0;
            }
            return entries;
        }

    }  // namespace

    TEST_F(UIWebTest, ADocumentNestedAHundredThousandDeepKeepsTheFirstLevelsAndSaysSo) {
        const String html = Repeat("<div>", 100000);
        const auto compiled = Compile(html);
        EXPECT_TRUE(Mentions(compiled->report, "nested deeper than 64"));
        EXPECT_EQ(compiled->report.elements, UIHtmlParser::kMaxDepth);
        EXPECT_FALSE(Mentions(compiled->report, "never closed")) << "a limit ended the read: that is the entry, not a second one";
    }

    TEST_F(UIWebTest, ANestingAtTheLimitIsKeptWhole) {
        const String html = Format("{}{}", Repeat("<div>", UIHtmlParser::kMaxDepth), Repeat("</div>", UIHtmlParser::kMaxDepth));
        const auto compiled = Compile(html);
        EXPECT_FALSE(Mentions(compiled->report, "nested deeper"));
        EXPECT_EQ(compiled->report.elements, UIHtmlParser::kMaxDepth);
    }

    TEST_F(UIWebTest, MoreNodesThanTheLimitAreLeftOutWithOneEntry) {
        const auto compiled = Compile(Repeat("<div></div>", 20000));
        EXPECT_TRUE(Mentions(compiled->report, "more than 8192 elements"));
        EXPECT_LE(compiled->report.elements, UIHtmlParser::kMaxNodes);
        EXPECT_EQ(compiled->IssuesMentioning("more than 8192 elements"), 1u);
    }

    TEST_F(UIWebTest, TheNodeLimitHitByTheTextOfAStyleIsTheOneEntry) {
        UIWebReport report;
        // The document node and the elements leave room for the <style> alone, so its text is over the limit
        (void)UIHtmlParser::Parse(Format("{}<style>a</style>", Repeat("<br>", UIHtmlParser::kMaxNodes - 1)), report);
        EXPECT_EQ(report.issues.size(), 1u);
        EXPECT_TRUE(Mentions(report, "more than 8192 elements"));
    }

    TEST_F(UIWebTest, ADocumentOverTheSizeLimitIsCutWithAnEntry) {
        const String html = Format("<span id=\"s\">{}</span>", String(2 * UIHtmlParser::kMaxDocumentBytes, 'a'));
        const auto compiled = Compile(html);
        EXPECT_TRUE(Mentions(compiled->report, "document is longer than 1048576 bytes"));
    }

    TEST_F(UIWebTest, AStyleSheetOfTenMegabytesIsReadUpToTheLimit) {
        const String css = Repeat(".a { width: 1px; }\n", 10 * 1024 * 1024 / 19);
        const CompiledWithSheet compiled = CompileWithSheet("<div id=\"a\" class=\"a\"></div>", css);
        EXPECT_TRUE(Mentions(compiled.report, "style sheet is longer than 1048576 bytes"));
        EXPECT_LE(compiled.report.rules, UICssParser::kMaxRules);
        EXPECT_TRUE(Mentions(compiled.report, "more than 1024 rules"));
    }

    TEST_F(UIWebTest, ASelectorOfOneMegabyteIsLeftOutAndTheRuleAfterItStays) {
        const String css = Format(".{} {{ width: 5px; }}\n#b {{ width: 7px; }}", String(1024 * 1024 - 100, 'a'));
        const CompiledWithSheet compiled = CompileWithSheet("<div id=\"b\"></div>", css);
        EXPECT_TRUE(Mentions(compiled.report, "selector longer than 1024 bytes"));
        EXPECT_EQ(compiled.report.rules, 1u);
        for (const UIWebIssue& issue : compiled.report.issues) {
            EXPECT_LE(issue.message.size(), UIWebReport::kMaxMessageBytes);
        }
    }

    TEST_F(UIWebTest, ASelectorOfTooManyPartsAndARuleOfTooManySelectorsAreLeftOut) {
        const String parts = Format("{}span", Repeat("div ", UICssParser::kMaxSelectorParts));
        const auto tooLong = Compile("<div id=\"a\"></div>", Format("{} {{ width: 1px; }}", parts));
        EXPECT_TRUE(Mentions(tooLong->report, "more than 16 parts"));
        EXPECT_EQ(tooLong->report.rules, 0u);

        const String atTheLimit = Format("{}span", Repeat("div ", UICssParser::kMaxSelectorParts - 1));
        const auto fits = Compile("<div id=\"a\"></div>", Format("{} {{ width: 1px; }}", atTheLimit));
        EXPECT_FALSE(Mentions(fits->report, "more than 16 parts"));
        EXPECT_EQ(fits->report.rules, 1u);

        const auto list = Compile("<div id=\"a\"></div>", Format("{}#a {{ width: 3px; }}", Repeat("a, ", 40)));
        EXPECT_TRUE(Mentions(list->report, "more than 32 selectors"));
    }

    TEST_F(UIWebTest, DeclarationsRulesAndMediaBlocksPastTheirLimitsAreLeftOut) {
        const auto declarations = Compile("<div id=\"a\"></div>", Format("#a {{ {}}}", Repeat("width: 1px; ", 300)));
        EXPECT_TRUE(Mentions(declarations->report, "more than 256 declarations"));
        EXPECT_EQ(declarations->report.declarations, UICssParser::kMaxDeclarationsPerRule);

        const auto rules = Compile("<div id=\"a\"></div>", Repeat(".x { width: 1px; }\n", 3000));
        EXPECT_EQ(rules->report.rules, UICssParser::kMaxRules);
        EXPECT_TRUE(Mentions(rules->report, "more than 1024 rules"));

        const auto totalDeclarations = Compile("<div id=\"a\"></div>", Repeat(Format(".x {{ {}}}\n", Repeat("width: 1px; ", 200)), 100));
        EXPECT_TRUE(Mentions(totalDeclarations->report, "more than 16384 declarations"));

        const auto medias = Compile("<div id=\"a\"></div>", Repeat("@media (min-width: 100px) { #a { width: 1px; } }\n", 20));
        EXPECT_EQ(medias->report.mediaBlocks, UICssParser::kMaxMediaBlocks);
        EXPECT_TRUE(Mentions(medias->report, "more than 16 @media blocks"));

        const auto queries = Compile("<div id=\"a\"></div>", Format("@media {}(max-width: 90px) {{ #a {{ width: 1px; }} }}", Repeat("(min-width: 100px), ", 12)));
        EXPECT_TRUE(Mentions(queries->report, "more than 8 queries"));
        EXPECT_LE(queries->report.variants, UICssParser::kMaxMediaAlternatives);
    }

    TEST_F(UIWebTest, AnElementWithTooManyOrTooLongAttributesLosesThem) {
        const auto many = Compile(Format("<div id=\"a\" {}></div>", Repeat("data-x=\"1\" ", 100)));
        EXPECT_TRUE(Mentions(many->report, "more than 64 attributes"));
        EXPECT_TRUE(static_cast<bool>(many->Find("a"))) << "the element itself stays";

        const auto longValue = Compile(Format("<div id=\"a\" title=\"{}\"></div>", String(UIHtmlParser::kMaxAttributeBytes + 1, 'x')));
        EXPECT_TRUE(Mentions(longValue->report, "longer than 16384 bytes"));
        EXPECT_EQ(longValue->report.elements, 1u);
    }

    TEST_F(UIWebTest, NumericEntitiesAtTheEdgesOfUnicodeBecomeAQuestionMark) {
        // 0, a surrogate, one past the last code point and a number that does not fit 32 bits; the last real one and a plain one are decoded
        const auto compiled = Compile("<span id=\"t\">&#0;|&#xD800;|&#xDFFF;|&#x110000;|&#4294967296;|&#x10FFFF;|&#65;</span>");
        const String text = compiled->ComponentAttr("t", "UITextComponent", "text");
        EXPECT_EQ(text.substr(0, String("?|?|?|?|&#4294967296;|").size()), "?|?|?|?|&#4294967296;|");
        EXPECT_NE(text.find("\xF4\x8F\xBF\xBF"), String::npos);
        EXPECT_EQ(text.substr(text.size() - 1), "A");
    }

    TEST_F(UIWebTest, MoreIssuesThanTheReportKeepsAreCountedAndSaidOnce) {
        String css = "#a {";
        for (size_t i = 0; i < 500; ++i) {
            AppendFormat(css, " unknown-{}: 1;", i);
        }
        css += " }";
        const auto compiled = Compile("<div id=\"a\"></div>", css);
        EXPECT_EQ(compiled->report.issues.size(), UIWebReport::kMaxIssues + 1);
        EXPECT_GT(compiled->report.issuesDropped, 0u);
        EXPECT_TRUE(Mentions(compiled->report, "more issues follow"));
        EXPECT_EQ(compiled->IssuesMentioning("more issues follow"), 1u);
    }

    TEST_F(UIWebTest, AMessageThatRepeatsTheFileHasNoLineBreakAndIsCut) {
        const String name = Format("bad\nname{}", String(1000, 'z'));
        const auto compiled = Compile("<div id=\"a\"></div>", Format("#a {{ {}: 1; }}", name));
        ASSERT_TRUE(compiled->report.HasIssues());
        for (const UIWebIssue& issue : compiled->report.issues) {
            EXPECT_LE(issue.message.size(), UIWebReport::kMaxMessageBytes);
            EXPECT_EQ(issue.message.find('\n'), String::npos);
        }
        // A cut never leaves half of a UTF-8 character: the text is Cyrillic, two bytes a letter, and the cut falls between the two bytes of one
        const auto cyrillic = Compile("<div id=\"a\"></div>", Format("#a {{ {}: 1; }}", Repeat("\xD0\xB1", 400)));
        ASSERT_TRUE(cyrillic->report.HasIssues());
        const String& message = cyrillic->report.issues[0].message;
        const size_t dots = message.find("...");
        ASSERT_NE(dots, String::npos);
        EXPECT_EQ(static_cast<uint8_t>(message[dots - 1]) & 0xC0, 0x80) << "the character before the dots is whole: it ends in a continuation byte";
        EXPECT_EQ(static_cast<uint8_t>(message[dots - 2]) & 0xFF, 0xD0);
        EXPECT_NE(message.find("is not supported"), String::npos) << "the reason is not cut away";
    }

    TEST_F(UIWebTest, AnIssueOfAStartTagThatSpansLinesIsOnTheLineItStarts) {
        const auto compiled = Compile("<div id=\"a\">\n<blink\n   id=\"b\"\n   title=\"x\"></blink></div>");
        bool found = false;
        for (const UIWebIssue& issue : compiled->report.issues) {
            if (issue.message.find("<blink> is not supported") != String::npos) {
                EXPECT_EQ(issue.line, 2u);
                found = true;
            }
        }
        EXPECT_TRUE(found);
    }

    TEST_F(UIWebTest, AnInlineStyleWithLineBreaksReportsInsideTheDocument) {
        const String html = "<div id=\"a\" style=\"\nbogus: 1;\nwidth: 5px\n\"></div>";
        const auto compiled = Compile(html);
        size_t lines = 1;
        for (const char c : html) {
            lines += c == '\n' ? 1 : 0;
        }
        ASSERT_TRUE(compiled->report.HasIssues());
        for (const UIWebIssue& issue : compiled->report.issues) {
            EXPECT_LE(issue.line, lines);
        }
    }

    TEST_F(UIWebTest, ADescendantSelectorOverADeepChainCostsTheChainNotTheNumberOfWaysThroughIt) {
        // `span` is never an ancestor, so every way down the chain of 60 divs fails at the end: without memory that is the number of ways to choose 14 of 60,
        // and the case never ends (the ctest timeout fails it); what it costs with the memory is the benchmark `ui-web-limits`
        const String selector = Format("span {}div", Repeat("div ", 14));
        const auto compiled = Compile(Format("{}{}", Repeat("<div>", 60), Repeat("</div>", 60)), Format("{} {{ width: 1px; }}", selector));
        EXPECT_FALSE(compiled->report.HasIssues());
    }

    TEST_F(UIWebTest, DescendantAndChildCombinatorsStillMatchThroughTheMemory) {
        const auto compiled = Compile(R"(<div id="outer" class="o"><section><div id="mid"><p id="leaf">x</p></div></section></div><div id="alone"></div>)",
                                      ".o div > p { color: #ff0000; } .o section p { width: 11px; } section > p { height: 7px; } div div p { left: 3px; }");
        EXPECT_EQ(compiled->ComponentAttr("leaf", "UITextComponent", "textColor"), "255,0,0,255");
        EXPECT_EQ(compiled->Attr("leaf", "width"), "11");
        EXPECT_EQ(compiled->Attr("leaf", "height"), "");
    }

    TEST_F(UIWebTest, ClassesSeparatedByAnyWhiteSpaceMatch) {
        const auto compiled = Compile("<div id=\"a\" class=\" one\ttwo\nthree  \"></div>", ".two { width: 3px; } .three { height: 4px; } .one.two.three { left: 1px; } .on { top: 9px; }");
        EXPECT_EQ(compiled->Attr("a", "width"), "3");
        EXPECT_EQ(compiled->Attr("a", "height"), "4");
        EXPECT_EQ(compiled->Attr("a", "x"), "1");
        EXPECT_EQ(compiled->Attr("a", "y"), "");
    }

    TEST_F(UIWebTest, TheCascadeWorkIsBoundedAndTheReportSaysWhenItRanOut) {
        const auto compiled = Compile(Repeat("<div class=\"x\"></div>", 4000), Repeat(".x { width: 1px; }\n", 1000));
        EXPECT_TRUE(Mentions(compiled->report, "too large for this document"));
        EXPECT_EQ(compiled->IssuesMentioning("too large for this document"), 1u);
    }

    TEST_F(UIWebTest, AHostileCascadeStopsWhenItsWorkIsSpentAndTheReportSaysSo) {
        const HostileCascade hostile = MakeHostileCascade();
        ASSERT_LE(hostile.css.size(), UICssParser::kMaxSheetBytes) << "the sheet must be read whole, or the cascade never has the work";
        const CompiledWithSheet compiled = CompileWithSheet(hostile.html, hostile.css);
        EXPECT_EQ(CountWorkSpentEntries(compiled.report), 1u);
    }

    // The next three would run into the time limit of the test, or out of memory, with a quadratic reader or a child that copies what its ancestors matched
    TEST_F(UIWebTest, AMegabyteOfAmpersandsWithoutASemicolonStaysText) {
        const String html = MakeAmpersandDocument();
        UIWebReport report;
        const auto doc = UIHtmlParser::Parse(html, report);
        const UIHtmlNode& p = doc.nodes[doc.nodes[0].children.at(0)];
        EXPECT_EQ(doc.nodes[p.children.at(0)].text.size(), UIHtmlParser::kMaxDocumentBytes - 16);
    }

    TEST_F(UIWebTest, AMegabyteOfAtRulesWithoutASemicolonIsReported) {
        const CompiledWithSheet compiled = CompileWithSheet("<div></div>", MakeAtRuleSheet());
        EXPECT_TRUE(Mentions(compiled.report, "@a is not supported"));
    }

    TEST_F(UIWebTest, ChildrenOfElementsThatMatchedEveryDeclarationCompile) {
        const HostileCascade hostile = MakeNestedHostileCascade();
        ASSERT_LE(hostile.css.size(), UICssParser::kMaxSheetBytes);
        const CompiledWithSheet compiled = CompileWithSheet(hostile.html, hostile.css);
        EXPECT_EQ(CountWorkSpentEntries(compiled.report), 1u);
    }

    /// The perf set reads the line it prints (`.claude/rules/perf-project.md`, `ui-web-limits`)
    TEST_F(UIWebTest, DISABLED_TheDocumentsAtTheLimitsCost) {
        const Stopwatch watch;
        (void)Compile(Repeat("<div>", 100000));
        (void)Compile(Repeat("<div></div>", 20000));
        (void)CompileWithSheet("<div id=\"a\" class=\"a\"></div>", Repeat(".a { width: 1px; }\n", 10 * 1024 * 1024 / 19));
        (void)Compile(Repeat("<div class=\"x\"></div>", 4000), Repeat(".x { width: 1px; }\n", 1000));
        (void)Compile(Format("{}{}", Repeat("<div>", 60), Repeat("</div>", 60)), Format("span {}div {{ width: 1px; }}", Repeat("div ", 14)));
        const HostileCascade hostile = MakeHostileCascade();
        (void)CompileWithSheet(hostile.html, hostile.css);
        (void)Compile(MakeAmpersandDocument());
        (void)CompileWithSheet("<div></div>", MakeAtRuleSheet());
        const HostileCascade nested = MakeNestedHostileCascade();
        (void)CompileWithSheet(nested.html, nested.css);
        std::printf("UIWebLimits total_ms=%.1f\n", watch.Seconds() * 1000.0);
    }

    TEST_F(UIWebTest, ThousandsOfVariantElementsWithoutAnIdGetNamesOfTheirOwn) {
        const auto compiled = Compile(Format("<div id=\"div-2\"></div>{}", Repeat("<div class=\"x\"></div>", 2000)), "@media (min-width: 1px) { .x { width: 5px; } }");
        Set<String> names;
        for (const pugi::xpath_node node : compiled->document.select_nodes("//element")) {
            names.insert(node.node().attribute("name").as_string());
        }
        EXPECT_EQ(names.size(), 2001u) << "every element has a name of its own, the id `div-2` is not given again";
    }

    TEST_F(UIWebTest, NumbersThatAreNotFiniteAreNotUnderstoodInAColorALengthARatioOrAGrowFactor) {
        const auto compiled = Compile(R"(<div id="a"></div>)", "#a { background: rgb(nan, 0, 0); color: rgba(0, 0, 0, inf); width: inf; height: -infpx; aspect-ratio: nan; flex: nan; }");
        EXPECT_EQ(compiled->report.declarationsUnsupported, 6u);
        EXPECT_FALSE(compiled->Has("a", "width"));
        EXPECT_FALSE(compiled->Has("a", "color"));

        EXPECT_FALSE(UIWebText::ParseColor("rgb(inf, 0, 0)"));
        EXPECT_FALSE(UIWebText::ParseColor("rgb(0, 0, 0, nan)"));
        EXPECT_FALSE(UIWebText::ParsePixels("nan"));
        EXPECT_FALSE(UIWebText::ParsePixels("-inf"));
        EXPECT_TRUE(UIWebText::ParsePixels("-12px"));

        const auto media = Compile(R"(<div id="a"></div>)", "@media (min-aspect-ratio: nan) { #a { width: 1px; } } @media (aspect-ratio: 16/inf) { #a { width: 1px; } }");
        EXPECT_EQ(media->report.mediaBlocks, 0u);
    }

    TEST_F(UIWebTest, OpacityIsANumberOrAPercentageFromZeroToOne) {
        const auto compiled = Compile(R"(<div id="a"></div><span id="b">B</span><button id="c" data-action="X">C</button><div id="d"></div><div id="e"></div><div id="f"></div>)",
                                      "#a { opacity: .5 } #b { opacity: 25% } #c { opacity: 0 } #d { opacity: 1 } #e { opacity: 1.5 } #f { opacity: half }");
        ASSERT_FALSE(compiled->deserializeErrors) << compiled->xml.c_str();
        EXPECT_EQ(compiled->Attr("a", "opacity"), "0.5");
        EXPECT_EQ(compiled->Attr("b", "opacity"), "0.25");
        EXPECT_EQ(compiled->Attr("c", "opacity"), "0");
        EXPECT_FALSE(compiled->Has("d", "opacity")) << "1 is the default";
        EXPECT_FALSE(compiled->Has("e", "opacity"));
        EXPECT_FALSE(compiled->Has("f", "opacity"));
        EXPECT_EQ(compiled->IssuesMentioning("'opacity: 1.5' is not understood"), 1u);
        EXPECT_EQ(compiled->IssuesMentioning("'opacity: half' is not understood"), 1u);
        EXPECT_EQ(compiled->report.issues.size(), 2u);
        EXPECT_FLOAT_EQ(Require(compiled->Element("a")).opacity, 0.5f);
        EXPECT_FLOAT_EQ(Require(compiled->Element("c")).opacity, 0.0f);
    }

    TEST_F(UIWebTest, APanelWithOpacityAndAFadeCompilesToTheXmlWrittenByHand) {
        const auto compiled = Compile(R"(<div id="p" class="card"></div>)", ".card { width: 200px; height: 100px; background: #112233; opacity: .8; transition: opacity .2s ease-out }");
        EXPECT_FALSE(compiled->report.HasIssues()) << compiled->report.issues[0].message.c_str();
        const UIScreenContent expected = ReadXml(R"(<ui><elements><element type="UIElement" name="p" color="17,34,51,255" width="200" height="100" opacity="0.8" blocksInput="true">
            <components><component type="UITransitionComponent" duration="0.2"/></components></element></elements></ui>)");
        ExpectSameElements(expected.elements, compiled->content.elements);
        const auto* transition = Require(compiled->Element("p")).GetComponent<UITransitionComponent>();
        ASSERT_NE(transition, nullptr) << compiled->xml.c_str();
        EXPECT_TRUE(transition->fade);
        EXPECT_FLOAT_EQ(transition->duration, 0.2f);
        EXPECT_EQ(transition->ease, EaseType::QuadOut);
        EXPECT_FLOAT_EQ(transition->scaleFrom, 1.0f);
        EXPECT_FALSE(transition->inputDuringTransition);
        EXPECT_FALSE(compiled->Has("p", "duration")) << "the transition keys are the component's, not the element's";
        EXPECT_EQ(compiled->Attr("p", "stateDuration"), "");
    }

    TEST_F(UIWebTest, ATransformTransitionTakesItsEndValuesFromTheEngineProperties) {
        const auto compiled =
            Compile(R"(<div id="p"></div>)", "#p { transition: opacity 150ms linear, transform 150ms linear; -be-transition-scale: 0.9; -be-transition-slide: 0px 24px; -be-transition-input: allow }");
        EXPECT_FALSE(compiled->report.HasIssues()) << compiled->report.issues[0].message.c_str();
        const auto* transition = Require(compiled->Element("p")).GetComponent<UITransitionComponent>();
        ASSERT_NE(transition, nullptr) << compiled->xml.c_str();
        EXPECT_TRUE(transition->fade);
        EXPECT_FLOAT_EQ(transition->duration, 0.15f);
        EXPECT_EQ(transition->ease, EaseType::Linear);
        EXPECT_FLOAT_EQ(transition->scaleFrom, 0.9f);
        EXPECT_FLOAT_EQ(transition->slideX, 0.0f);
        EXPECT_FLOAT_EQ(transition->slideY, 24.0f);
        EXPECT_TRUE(transition->inputDuringTransition);

        const auto onlyMove = Compile(R"(<div id="p"></div>)", "#p { transition: transform .3s ease-in; -be-transition-slide: -40px 0px }");
        EXPECT_FALSE(onlyMove->report.HasIssues());
        const auto* move = Require(onlyMove->Element("p")).GetComponent<UITransitionComponent>();
        ASSERT_NE(move, nullptr) << onlyMove->xml.c_str();
        EXPECT_FALSE(move->fade) << "no opacity in the list: no fade";
        EXPECT_FLOAT_EQ(move->slideX, -40.0f);
        EXPECT_EQ(move->ease, EaseType::QuadIn);
    }

    TEST_F(UIWebTest, TheFirstTimeOfOpacityAndTransformIsTheDuration) {
        const auto transformFirst = Compile(R"(<div id="p"></div>)", "#p { transition: transform 300ms, opacity 100ms; -be-transition-scale: 0.9 }");
        const auto* first = Require(transformFirst->Element("p")).GetComponent<UITransitionComponent>();
        ASSERT_NE(first, nullptr) << transformFirst->xml.c_str();
        EXPECT_FLOAT_EQ(first->duration, 0.3f);
        EXPECT_EQ(transformFirst->IssuesMentioning("share one duration"), 1u);

        const auto opacityFirst = Compile(R"(<div id="p"></div>)", "#p { transition: opacity 100ms, transform 300ms; -be-transition-scale: 0.9 }");
        const auto* second = Require(opacityFirst->Element("p")).GetComponent<UITransitionComponent>();
        ASSERT_NE(second, nullptr) << opacityFirst->xml.c_str();
        EXPECT_FLOAT_EQ(second->duration, 0.1f);
        EXPECT_EQ(opacityFirst->IssuesMentioning("share one duration"), 1u);

        // A transform with no end values does nothing, so it does not take the time of the fade
        const auto noEnd = Compile(R"(<div id="p"></div>)", "#p { transition: transform 300ms, opacity 100ms }");
        const auto* fadeOnly = Require(noEnd->Element("p")).GetComponent<UITransitionComponent>();
        ASSERT_NE(fadeOnly, nullptr) << noEnd->xml.c_str();
        EXPECT_FLOAT_EQ(fadeOnly->duration, 0.1f);
    }

    TEST_F(UIWebTest, AZeroTransitionScaleIsAccepted) {
        const auto compiled = Compile(R"(<div id="p"></div>)", "#p { transition: opacity .2s, transform .2s; -be-transition-scale: 0 }");
        EXPECT_FALSE(compiled->report.HasIssues()) << compiled->report.issues[0].message.c_str();
        const auto* transition = Require(compiled->Element("p")).GetComponent<UITransitionComponent>();
        ASSERT_NE(transition, nullptr) << compiled->xml.c_str();
        EXPECT_FLOAT_EQ(transition->scaleFrom, 0.0f);

        const auto negative = Compile(R"(<div id="p"></div>)", "#p { transition: transform .2s; -be-transition-scale: -1 }");
        EXPECT_EQ(negative->IssuesMentioning("'-be-transition-scale: -1' is not understood"), 1u);
    }

    TEST_F(UIWebTest, TheCssEasingsMapToTheEngineCurves) {
        const Pair<const char*, EaseType> cases[] = {{"linear", EaseType::Linear},    {"ease", EaseType::QuadInOut},        {"ease-in", EaseType::QuadIn},
                                                     {"ease-out", EaseType::QuadOut}, {"ease-in-out", EaseType::QuadInOut}, {"", EaseType::QuadInOut}};
        for (const auto& [word, ease] : cases) {
            const auto compiled = Compile(R"(<div id="p"></div>)", Format("#p {{ transition: opacity .1s {} }}", word));
            const auto* transition = Require(compiled->Element("p")).GetComponent<UITransitionComponent>();
            ASSERT_NE(transition, nullptr) << word;
            EXPECT_EQ(transition->ease, ease) << "'" << word << "' (no word is CSS's `ease`)";
            EXPECT_FALSE(compiled->report.HasIssues()) << word;
        }
        const auto bezier = Compile(R"(<div id="p"></div>)", "#p { transition: opacity .1s cubic-bezier(0, 0, 1, 1) }");
        EXPECT_EQ(Require(bezier->Element("p")).GetComponent<UITransitionComponent>(), nullptr);
        EXPECT_EQ(bezier->IssuesMentioning("'transition: opacity .1s cubic-bezier(0, 0, 1, 1)' is not understood"), 1u);
    }

    TEST_F(UIWebTest, TheColorTransitionsOfAButtonAreItsStateDuration) {
        const auto compiled = Compile(R"(<button id="b" data-action="X">B</button><button id="c" data-action="X">C</button><button id="d" data-action="X">D</button>)",
                                      "#b { transition: background-color .15s } #c { transition: all 200ms ease-in-out } #d { transition: color .1s, border-color .1s }"
                                      " button { background: #202020 } button:hover { background: #303030 }");
        ASSERT_FALSE(compiled->deserializeErrors) << compiled->xml.c_str();
        EXPECT_FALSE(compiled->report.HasIssues()) << compiled->report.issues[0].message.c_str();
        EXPECT_EQ(compiled->Attr("b", "stateDuration"), "0.15");
        EXPECT_EQ(compiled->Attr("c", "stateDuration"), "0.2");
        EXPECT_EQ(compiled->Attr("d", "stateDuration"), "0.1");
        EXPECT_FLOAT_EQ(Require(compiled->Element("b")).stateDuration, 0.15f);
        EXPECT_EQ(Require(compiled->Element("b")).GetComponent<UITransitionComponent>(), nullptr) << "the state look is not a show / hide";
        EXPECT_TRUE(compiled->Find("b").child("components").child("component").attribute("type"));
    }

    TEST_F(UIWebTest, ATransitionOfAToggleAndASliderGoesToTheirComponents) {
        const auto compiled =
            Compile(R"(<div id="t" data-widget="toggle" data-bind="v">T</div><div id="s" data-widget="slider" data-bind="w"></div>)", "#t, #s { transition: opacity .25s ease-out; opacity: .9 }");
        ASSERT_FALSE(compiled->deserializeErrors) << compiled->xml.c_str();
        EXPECT_NE(Require(compiled->Element("t")).GetComponent<UITransitionComponent>(), nullptr);
        EXPECT_NE(Require(compiled->Element("s")).GetComponent<UITransitionComponent>(), nullptr);
        EXPECT_FALSE(compiled->Has("t", "duration"));
        EXPECT_FALSE(compiled->Has("s", "duration"));
        EXPECT_EQ(compiled->Attr("t", "opacity"), "0.9");
    }

    TEST_F(UIWebTest, WhatATransitionCannotDoIsReportedOnceEach) {
        const auto compiled = Compile(R"(<div id="a"></div><div id="b"></div><div id="c"></div><div id="d"></div><div id="e"></div><div id="f"></div><div id="g"></div>)",
                                      "#a { transition: opacity .2s .1s } "                            // a delay
                                      "#b { transition: opacity .2s, width .2s } "                     // one entry the engine does not animate
                                      "#c { transition: width .2s } "                                  // nothing it can place
                                      "#d { animation: fade 1s } "                                     // not supported at all
                                      "#e { transition: transform .2s } "                              // no end values
                                      "#f { -be-transition-scale: 0.9 } "                              // end values with no transform
                                      "#g { transition: opacity .2s; -be-transition-input: maybe }");  // a bad value
        ASSERT_FALSE(compiled->deserializeErrors) << compiled->xml.c_str();
        EXPECT_EQ(compiled->IssuesMentioning("a transition delay is not supported"), 1u);
        EXPECT_EQ(compiled->IssuesMentioning("'width .2s' is not supported: left out"), 1u);
        EXPECT_EQ(compiled->IssuesMentioning("'transition: width .2s' is not understood"), 1u);
        EXPECT_EQ(compiled->IssuesMentioning("property 'animation' is not supported"), 1u);
        EXPECT_EQ(compiled->IssuesMentioning("needs -be-transition-scale or -be-transition-slide"), 1u);
        EXPECT_EQ(compiled->IssuesMentioning("only apply with `transform` in transition"), 1u);
        EXPECT_EQ(compiled->IssuesMentioning("'-be-transition-input: maybe' is not understood"), 1u);
        EXPECT_EQ(compiled->report.issues.size(), 7u);
        EXPECT_NE(Require(compiled->Element("a")).GetComponent<UITransitionComponent>(), nullptr) << "the fade stays, the delay is dropped";
        EXPECT_NE(Require(compiled->Element("b")).GetComponent<UITransitionComponent>(), nullptr);
        EXPECT_EQ(Require(compiled->Element("c")).GetComponent<UITransitionComponent>(), nullptr);
        EXPECT_EQ(Require(compiled->Element("e")).GetComponent<UITransitionComponent>(), nullptr);
    }

    TEST_F(UIWebTest, ATransitionNoneAndATimeOfZeroMakeNoComponent) {
        const auto compiled = Compile(R"(<div id="a" class="x"></div><div id="b"></div>)", ".x { transition: opacity .2s } #a { transition: none } #b { transition: opacity 0s }");
        EXPECT_FALSE(compiled->report.HasIssues());
        EXPECT_EQ(Require(compiled->Element("a")).GetComponent<UITransitionComponent>(), nullptr);
        EXPECT_EQ(Require(compiled->Element("b")).GetComponent<UITransitionComponent>(), nullptr) << "a time of 0 is no animation";
    }

    // ---- scroll views ----------------------------------------------------------------------------------------------------------

    namespace {

        // A page that scrolls down, with a list of cards in it that scrolls sideways, once in HTML + CSS and once as the XML it stands for
        constexpr const char* kScrollHtml = R"(
<div id="Page">
  <div id="Strip">
    <div id="First" class="card"></div>
    <div class="card"></div>
    <div class="card"></div>
  </div>
  <div id="Tail"></div>
</div>)";

        constexpr const char* kScrollCss = R"(
#Page { width: 400px; height: 300px; display: flex; flex-direction: column; gap: 10px; padding: 10px; overflow: auto; -be-scroll-bar: always; -be-thumb-color: #ff8800 }
#Strip { width: 380px; height: 100px; display: flex; gap: 8px; overflow: auto; -be-scroll-snap: start }
.card { width: 150px; height: 100px; background: #333333 }
#Tail { width: 380px; height: 500px; background: #222222 })";

        constexpr const char* kScrollXml = R"(<ui><elements>
  <element type="UIScrollView" name="Page" width="400" height="300" layout="Stack" direction="Vertical" spacing="10" padding="10" scrollAxis="Vertical" scrollBar="Always" thumbColor="255,136,0,255">
    <children>
      <element type="UIScrollView" name="Strip" width="380" height="100" layout="Stack" direction="Horizontal" spacing="8" scrollAxis="Horizontal" snap="Start">
        <children>
          <element type="UIElement" name="First" width="150" height="100" color="51,51,51,255" blocksInput="true"/>
          <element type="UIElement" width="150" height="100" color="51,51,51,255" blocksInput="true"/>
          <element type="UIElement" width="150" height="100" color="51,51,51,255" blocksInput="true"/>
        </children>
      </element>
      <element type="UIElement" name="Tail" width="380" height="500" color="34,34,34,255" blocksInput="true"/>
    </children>
  </element>
</elements></ui>)";

        void ExpectSameScroll(const UIElement* expected, const UIElement* actual, const char* name) {
            ASSERT_TRUE(expected != nullptr && expected->AsScrollView() != nullptr) << name;
            ASSERT_TRUE(actual != nullptr && actual->AsScrollView() != nullptr) << name;
            const UIScrollView& xml = *expected->AsScrollView();
            const UIScrollView& web = *actual->AsScrollView();
            EXPECT_EQ(xml.scrollAxis, web.scrollAxis) << name;
            EXPECT_EQ(xml.snap, web.snap) << name;
            EXPECT_EQ(xml.scrollBar, web.scrollBar) << name;
            EXPECT_EQ(xml.thumbColor, web.thumbColor) << name;
        }

    }  // namespace

    TEST_F(UIWebTest, OverflowAutoBuildsTheScrollViewsOfTheXml) {
        const auto compiled = Compile(kScrollHtml, kScrollCss);
        ASSERT_FALSE(compiled->deserializeErrors) << compiled->xml.c_str();
        EXPECT_FALSE(compiled->report.HasIssues()) << compiled->report.issues[0].message.c_str() << " / " << compiled->xml.c_str();

        const UIScreenContent expected = ReadXml(kScrollXml);
        ExpectSameElements(expected.elements, compiled->content.elements);
        LaidOut web(compiled->content);
        LaidOut xml(expected);
        web.At(1280.0f, 720.0f);
        xml.At(1280.0f, 720.0f);
        for (const char* name : {"Page", "Strip"}) {
            ExpectSameScroll(xml.Find(name), web.Find(name), name);
        }
        for (const char* name : {"Page", "Strip", "First", "Tail"}) {
            SCOPED_TRACE(name);
            ExpectSameRect(xml.Find(name), web.Find(name), name);
        }
    }

    TEST_F(UIWebTest, TheAxisOfAScrollViewFollowsOverflowAndTheFlexDirection) {
        const auto compiled =
            Compile(R"(<div id="plain"></div><div id="row"></div><div id="grid"></div><div id="column"></div><div id="columns"></div><div id="x"></div><div id="y"></div><div id="cross"></div>)"
                    R"(<div id="reset"></div>)",
                    "#plain { overflow: scroll } #row { display: flex; overflow: auto } #grid { display: flex; flex-wrap: wrap; overflow: auto }"
                    "#column { display: flex; flex-direction: column; overflow: auto } #columns { display: flex; flex-direction: column; flex-wrap: wrap; overflow: auto }"
                    "#x { overflow-x: auto } #y { display: flex; overflow-y: auto } #cross { overflow-x: hidden; overflow-y: auto }"
                    "#reset { overflow-x: auto; overflow: visible }");
        EXPECT_FALSE(compiled->report.HasIssues()) << compiled->report.issues[0].message.c_str();
        for (const auto& [name, axis] : {Pair<const char*, const char*>{"plain", "Vertical"},
                                         {"row", "Horizontal"},
                                         {"grid", "Vertical"},
                                         {"column", "Vertical"},
                                         {"columns", "Horizontal"},
                                         {"x", "Horizontal"},
                                         {"y", "Vertical"},
                                         {"cross", "Vertical"}}) {
            EXPECT_EQ(compiled->Attr(name, "type"), "UIScrollView") << name;
            EXPECT_EQ(compiled->Attr(name, "scrollAxis"), axis) << name;
        }
        EXPECT_EQ(compiled->Attr("reset", "type"), "UIElement") << "a later shorthand drops the longhand";
        EXPECT_FALSE(compiled->Has("reset", "scrollAxis"));
    }

    TEST_F(UIWebTest, OnlyPointerEventsNoneLetsAClickThroughAScrollView) {
        const auto compiled = Compile(R"(<div id="a"></div><div id="b"></div>)", "div { overflow: auto } #b { pointer-events: none }");
        EXPECT_FALSE(compiled->Has("a", "blocksInput")) << "a scroll view takes the pointer by itself, with no background";
        EXPECT_EQ(compiled->Attr("b", "blocksInput"), "false");
    }

    TEST_F(UIWebTest, OverflowThatNoScrollViewCanHonourIsReported) {
        const auto hidden = Compile(R"(<div id="d"></div>)", "#d { overflow: hidden }");
        EXPECT_EQ(hidden->IssuesMentioning("overflow: hidden is not supported"), 1u);
        EXPECT_EQ(hidden->Attr("d", "type"), "UIElement");

        const auto both = Compile(R"(<div id="d"></div>)", "#d { overflow-x: auto; overflow-y: scroll }");
        EXPECT_EQ(both->IssuesMentioning("a scroll view moves along one axis"), 2u);
        EXPECT_EQ(both->Attr("d", "scrollAxis"), "Vertical");

        const auto others = Compile(R"(<button id="b">B</button><img id="i" src="x"><input id="n"><span id="s">S</span><div id="t">text only</div>)"
                                    R"(<div id="w" data-widget="slider"></div><div id="g" data-widget="segmented"></div>)",
                                    "button, img, input, span, div { overflow: auto } #g { display: flex }");
        for (const char* tag : {"<button>", "<img>", "<input>", "<span>", "<div>"}) {
            EXPECT_EQ(others->IssuesMentioning(Format("overflow is left out on a {}", tag).c_str()), 1u) << tag;
        }
        for (const char* name : {"b", "i", "n", "s", "t", "w", "g"}) {
            EXPECT_NE(others->Attr(name, "type"), "UIScrollView") << name;
            EXPECT_FALSE(others->Has(name, "scrollAxis")) << name;
        }

        const auto body = Compile(R"(<body><div id="d"></div></body>)", "body { overflow: auto }");
        EXPECT_EQ(body->IssuesMentioning("overflow does not apply to <body>"), 1u);

        const auto stray = Compile(R"(<div id="d"></div>)", "#d { -be-scroll-snap: start; -be-scroll-bar: never }");
        EXPECT_EQ(stray->IssuesMentioning("apply to a scroll view only"), 2u);
        EXPECT_FALSE(stray->Has("d", "snap") || stray->Has("d", "scrollBar"));

        const auto image = Compile(R"(<div id="d"></div>)", "#d { overflow: auto; background-image: url(Plate) }");
        EXPECT_EQ(image->IssuesMentioning("background-image is not drawn by a scroll view"), 1u);
        EXPECT_FALSE(image->Has("d", "sprite"));

        const auto bad = Compile(R"(<div id="d"></div>)", "#d { overflow: clip; -be-scroll-snap: end; -be-scroll-bar: thin }");
        for (const char* declaration : {"'overflow: clip'", "'-be-scroll-snap: end'", "'-be-scroll-bar: thin'"}) {
            EXPECT_EQ(bad->IssuesMentioning(Format("{} is not understood", declaration).c_str()), 1u) << declaration;
        }
    }

    TEST_F(UIWebTest, AVariantOrAStateThatWouldChangeTheScrollingIsReported) {
        const auto compiled =
            Compile(R"(<div id="list"></div><div id="group"></div><button id="b">B</button>)", "#list { overflow: auto } button:hover { overflow: auto }"
                                                                                               "@media (orientation: portrait) { #list { -be-scroll-snap: start } #group { overflow: auto } }");
        EXPECT_EQ(compiled->IssuesMentioning("@media changes 'scrollAxis'"), 1u) << "the group would have to become a scroll view";
        EXPECT_EQ(compiled->IssuesMentioning("@media changes 'snap'"), 1u);
        EXPECT_EQ(compiled->IssuesMentioning("not 'scrollAxis' of a <button>"), 1u);
        EXPECT_FALSE(compiled->Has("group", "scrollAxis"));
    }

    /// A canvas of the elements a page compiles to
    class UIWebScrollTest : public UISceneFixture {
    protected:
        void SetUp() override {
            UISceneFixture::SetUp();
            CoreManager::GetTime().Reset();
        }

        void TearDown() override {
            UISceneFixture::TearDown();
            CoreManager::GetTime().Reset();
        }

        void Load(const Compiled& compiled) {
            StringXmlWriter elements;
            compiled.document.document_element().child("elements").print(elements, "", pugi::format_raw);
            ASSERT_NO_FATAL_FAILURE(LoadScene(Format(R"(<SceneManager><scenes><scene type="Scene" name="Main"><nodes><node name="Hud"><components>)"
                                                     R"(<component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize">{}</component>)"
                                                     R"(</components></node></nodes></scene></scenes></SceneManager>)",
                                                     elements.text.c_str())));
            ASSERT_TRUE(_canvas);
            Draw();
        }

        void Turn(float x, float y, float dx, float dy) {
            SDL_MouseWheelEvent event{};
            event.type = SDL_EVENT_MOUSE_WHEEL;
            event.mouse_x = x;
            event.mouse_y = y;
            event.x = dx;
            event.y = dy;
            CoreManager::GetUIInput().DispatchMouseWheel(event);
            // a glide of the wheel runs on game time, over the draws
            constexpr int kFrames = 8;
            constexpr double kFrame = 1.0 / 64.0;
            for (int i = 0; i < kFrames; ++i) {
                CoreManager::GetTime().Advance(kFrame);
                Draw();
            }
        }
    };

    TEST_F(UIWebScrollTest, TheWheelScrollsTheListsOfACompiledPage) {
        const auto compiled = Compile(kScrollHtml, kScrollCss);
        ASSERT_NO_FATAL_FAILURE(Load(*compiled));
        UIScrollView* page = El("Page").AsScrollView();
        UIScrollView* strip = El("Strip").AsScrollView();
        ASSERT_TRUE(page != nullptr && strip != nullptr);

        Turn(200.0f, 60.0f, 1.0f, 0.0f);
        EXPECT_GT(strip->GetOffset(), 0.0f) << "the list takes the sideways wheel";
        EXPECT_EQ(page->GetOffset(), 0.0f);

        Turn(200.0f, 200.0f, 0.0f, -1.0f);
        EXPECT_GT(page->GetOffset(), 0.0f);
    }

    // ---- lists -----------------------------------------------------------------------------------------------------------------

    namespace {

        // A list of heroes and a grid of cards over variables, once in HTML + CSS and once as the XML they stand for
        constexpr const char* kListHtml = R"(
<div id="Heroes" data-widget="list" data-bind="heroes">
  <div id="Hero" data-badge=".news">
    <span id="Title">{.name}, no. {$index}</span>
    <img id="Face" src="{.icon}">
    <div id="Health" data-widget="progress" data-bind=".health" data-max="100"></div>
    <button id="Pick" data-action="Pick" data-value="$index">Pick</button>
  </div>
</div>
<div id="Cards" data-widget="list" data-bind="cards">
  <span id="Card">{.name}</span>
</div>)";

        constexpr const char* kListCss = R"(
#Heroes { width: 400px; height: 300px; display: flex; flex-direction: column; gap: 8px; padding: 12px; overflow: auto; -be-scroll-snap: start; -be-scroll-bar: always; -be-thumb-color: #ff8800 }
#Hero   { height: 72px }
#Title  { width: 200px; height: 20px }
#Face   { left: 300px; width: 40px; height: 40px }
#Health { top: 40px; width: 200px; height: 8px }
#Pick   { top: 50px; width: 80px; height: 20px }
#Cards  { top: 300px; width: 400px; height: 200px; display: flex; flex-wrap: wrap; gap: 4px }
#Card   { width: 90px; height: 50px })";

        constexpr const char* kListXml = R"(<ui><elements>
  <element type="UIListView" name="Heroes" bind="heroes" width="400" height="300" spacing="8" padding="12" scrollAxis="Vertical" snap="Start" scrollBar="Always" thumbColor="255,136,0,255">
    <children>
      <element type="UIElement" name="Hero" height="72">
        <components><component type="UIBadgeComponent" bind=".news"/></components>
        <children>
          <element type="UIElement" name="Title" width="200" height="20">
            <components><component type="UITextComponent" text="{.name}, no. {$index}"/></components>
          </element>
          <element type="UIElement" name="Face" x="300" width="40" height="40">
            <components><component type="UIImageComponent" sprite="{.icon}"/></components>
          </element>
          <element type="UIProgressBar" name="Health" bind=".health" maxValue="100" y="40" width="200" height="8"/>
          <element type="UIElement" name="Pick" y="50" width="80" height="20">
            <components>
              <component type="UITextComponent" text="Pick" align="Center" verticalAlign="Center" wrap="false"/>
              <component type="UIInputClicker" action="Pick" value="$index"/>
            </components>
          </element>
        </children>
      </element>
    </children>
  </element>
  <element type="UIListView" name="Cards" bind="cards" y="300" width="400" height="200" wrapChildren="true" spacing="4" scrollAxis="Vertical">
    <children>
      <element type="UIElement" name="Card" width="90" height="50">
        <components><component type="UITextComponent" text="{.name}"/></components>
      </element>
    </children>
  </element>
</elements></ui>)";

    }  // namespace

    TEST_F(UIWebTest, AListAndAGridCompileToTheElementsOfTheXml) {
        const auto compiled = Compile(kListHtml, kListCss);
        ASSERT_FALSE(compiled->deserializeErrors) << compiled->xml.c_str();
        ASSERT_TRUE(compiled->report.issues.empty()) << compiled->report.issues[0].message.c_str();

        pugi::xml_document reference;
        ASSERT_TRUE(reference.load_string(kListXml));
        for (pugi::xml_node element : reference.child("ui").child("elements").children()) {
            ExpectSameAttributes(element, compiled->Find(element.attribute("name").as_string()));
        }
        ASSERT_NE(compiled->Element("Heroes"), nullptr);
        EXPECT_NE(compiled->Element("Heroes")->AsListView(), nullptr);
    }

    TEST_F(UIWebTest, TheTokensOfAListItemGoIntoTheFieldsThatTakeThem) {
        const auto compiled = Compile(R"(<div data-widget="list"><div id="item">)"
                                      R"(<button id="b" data-action="Buy-$index" data-value="$index" data-icon="{.icon}" title="{.hint}">{.name}</button>)"
                                      R"(<span id="g" data-counter=".gold" data-badge=".news">-</span>)"
                                      R"(<div id="t" data-widget="toggle" data-bind=".on" data-action="Flip-$index">{.name}</div>)"
                                      R"(<div id="s" data-widget="slider" data-bind=".volume" data-action="Volume-$index"></div>)"
                                      R"(<div id="k" data-widget="segmented" data-bind=".size" style="display: flex"></div>)"
                                      R"(<input id="n" data-bind=".note" data-action="Note-$index" placeholder="{.hint} {$index}">)"
                                      R"(</div></div>)");
        ASSERT_FALSE(compiled->deserializeErrors) << compiled->xml.c_str();
        ASSERT_TRUE(compiled->report.issues.empty()) << compiled->report.issues[0].message.c_str() << " / " << compiled->xml.c_str();

        EXPECT_EQ(compiled->ComponentAttr("b", "UIInputClicker", "action"), "Buy-$index");
        EXPECT_EQ(compiled->ComponentAttr("b", "UIInputClicker", "value"), "$index");
        EXPECT_EQ(compiled->ComponentAttr("b", "UITooltipComponent", "text"), "{.hint}");
        EXPECT_EQ(compiled->ComponentAttr("bIcon", "UIImageComponent", "sprite"), "{.icon}");
        EXPECT_EQ(compiled->ComponentAttr("bCaption", "UITextComponent", "text"), "{.name}");
        EXPECT_EQ(compiled->ComponentAttr("g", "UICounterComponent", "bind"), ".gold");
        EXPECT_EQ(compiled->ComponentAttr("g", "UIBadgeComponent", "bind"), ".news");
        EXPECT_EQ(compiled->ComponentAttr("t", "UIToggleComponent", "bind"), ".on");
        EXPECT_EQ(compiled->ComponentAttr("t", "UIToggleComponent", "action"), "Flip-$index");
        EXPECT_EQ(compiled->ComponentAttr("tCaption", "UITextComponent", "text"), "{.name}");
        EXPECT_EQ(compiled->ComponentAttr("s", "UISliderComponent", "bind"), ".volume");
        EXPECT_EQ(compiled->ComponentAttr("s", "UISliderComponent", "action"), "Volume-$index");
        EXPECT_EQ(compiled->Attr("k", "bind"), ".size");
        EXPECT_EQ(compiled->ComponentAttr("n", "UITextFieldComponent", "bind"), ".note");
        EXPECT_EQ(compiled->ComponentAttr("n", "UITextFieldComponent", "action"), "Note-$index");
        EXPECT_EQ(compiled->ComponentAttr("n", "UITextFieldComponent", "placeholder"), "{.hint} {$index}");
    }

    TEST_F(UIWebTest, TheAxisOfAListFollowsOverflowElseTheFlexDirection) {
        const auto compiled =
            Compile(R"(<div id="plain" data-widget="list"><i></i></div><div id="row" data-widget="list"><i></i></div><div id="column" data-widget="list"><i></i></div>)"
                    R"(<div id="grid" data-widget="list"><i></i></div><div id="columns" data-widget="list"><i></i></div><div id="x" data-widget="list"><i></i></div>)"
                    R"(<div id="y" data-widget="list"><i></i></div><div id="hidden" data-widget="list"><i></i></div>)",
                    "#row { display: flex } #column { display: flex; flex-direction: column } #grid { display: flex; flex-wrap: wrap }"
                    "#columns { display: flex; flex-direction: column; flex-wrap: wrap } #x { overflow-x: scroll } #y { display: flex; overflow-y: auto } #hidden { overflow: hidden }");
        for (const UIWebIssue& issue : compiled->report.issues) {
            EXPECT_NE(issue.message.find("<i> is not supported"), String::npos) << issue.message.c_str();
        }
        for (const auto& [name, axis] : {Pair<const char*, const char*>{"plain", "Vertical"},
                                         {"row", "Horizontal"},
                                         {"column", "Vertical"},
                                         {"grid", "Vertical"},
                                         {"columns", "Horizontal"},
                                         {"x", "Horizontal"},
                                         {"y", "Vertical"},
                                         {"hidden", "Vertical"}}) {
            EXPECT_EQ(compiled->Attr(name, "type"), "UIListView") << name;
            EXPECT_EQ(compiled->Attr(name, "scrollAxis"), axis) << name;
        }
        EXPECT_EQ(compiled->Attr("grid", "wrapChildren"), "true");
        EXPECT_FALSE(compiled->Has("row", "wrapChildren"));
    }

    TEST_F(UIWebTest, AMisusedListIsReported) {
        const auto templates = Compile(R"(<div id="none" data-widget="list"></div><div id="two" data-widget="list"><div></div><div></div></div>)");
        EXPECT_EQ(templates->IssuesMentioning("needs an element inside it, the item template"), 1u);
        EXPECT_EQ(templates->IssuesMentioning("copies of its first element only"), 1u);
        EXPECT_EQ(templates->report.issues.size(), 2u);

        const auto text = Compile(R"(<div data-widget="list">{.name}</div>)");
        EXPECT_EQ(text->IssuesMentioning("text next to other elements is left out"), 1u);
        EXPECT_EQ(text->IssuesMentioning("needs an element inside it"), 1u);

        const auto places = Compile(R"(<button data-widget="list">B</button><div data-widget="list" data-counter="n"><div></div></div>)");
        EXPECT_EQ(places->IssuesMentioning("data-widget=\"list\" on a <button> is left out"), 1u);
        EXPECT_EQ(places->IssuesMentioning("data-counter needs an element with a text"), 1u);

        const auto styled = Compile(R"(<div id="l" data-widget="list"><div></div></div>)", "#l { display: flex; align-items: center; background-image: url(Plate) }");
        EXPECT_EQ(styled->IssuesMentioning("align-items does not apply to data-widget=\"list\""), 1u);
        EXPECT_EQ(styled->IssuesMentioning("background-image is not drawn by a scroll view"), 1u);
        EXPECT_FALSE(styled->Has("l", "crossAlign"));
        EXPECT_FALSE(styled->Has("l", "sprite"));

        const auto variant = Compile(R"(<div id="l" data-widget="list"><div></div></div>)", "@media (orientation: portrait) { #l { overflow-x: auto } }");
        EXPECT_EQ(variant->IssuesMentioning("@media changes 'scrollAxis'"), 1u) << "the axis of a list is not a variant's to change";
    }

    TEST_F(UIWebScrollTest, AListAndAGridOfACompiledPageShowTheirVariablesAndScroll) {
        UIVars& vars = CoreManager::GetUIVars();
        vars.Set("heroes"_intern, 1000);
        vars.Set("cards"_intern, 50);
        for (const char* hero : {"0", "500"}) {
            vars.Set(PoolString::Intern(StringView(Format("heroes.{}.name", hero))), "Ann");
            vars.Set(PoolString::Intern(StringView(Format("heroes.{}.icon", hero))), "ann");
            vars.Set(PoolString::Intern(StringView(Format("heroes.{}.health", hero))), "25");
        }
        vars.Set("cards.5.name"_intern, "Sixth");
        const auto compiled = Compile(kListHtml, kListCss);
        ASSERT_NO_FATAL_FAILURE(Load(*compiled));
        UIListView* heroes = El("Heroes").AsListView();
        UIListView* cards = El("Cards").AsListView();
        ASSERT_TRUE(heroes != nullptr && cards != nullptr);
        ASSERT_FALSE(heroes->GetShownChildren().empty());
        EXPECT_LT(heroes->GetShownChildren().size(), 10u);
        EXPECT_EQ(cards->GetColumns(), 4u);
        ASSERT_GT(cards->GetShownChildren().size(), 5u);
        EXPECT_EQ(ShownText(*cards->GetShownChildren()[5]), "Sixth");

        const ActionLog actions;
        const auto checkItem = [&](uint32_t index) {
            ASSERT_LT(index - heroes->GetFirstShown(), heroes->GetShownChildren().size());
            UIElement& item = *heroes->GetShownChildren()[index - heroes->GetFirstShown()];
            const UIElement& title = Require(item.FindByName("Title"_intern));
            EXPECT_EQ(ShownText(title), Format("Ann, no. {}", index));
            EXPECT_EQ(Require(Require(item.FindByName("Face"_intern)).GetComponent<UIImageComponent>()).sprite, "ann"_intern);
            EXPECT_FLOAT_EQ(static_cast<const UIProgressBar&>(Require(item.FindByName("Health"_intern))).GetFraction(), 0.25f);
            CoreManager::GetUIInput().DispatchMouseButtonDown(Button(50.0f, 70.0f, true));
            CoreManager::GetUIInput().DispatchMouseButtonUp(Button(50.0f, 70.0f, false));
            ASSERT_FALSE(actions.All().empty());
            EXPECT_EQ(actions.All().back().value.ToStringView(), Format("{}", index));
        };
        ASSERT_NO_FATAL_FAILURE(checkItem(0));

        Turn(200.0f, 150.0f, 0.0f, -1.0f);
        EXPECT_GT(heroes->GetOffset(), 0.0f);

        heroes->ScrollToItem(500);
        Draw();
        ASSERT_NO_FATAL_FAILURE(checkItem(500));
    }

    // ---- tabs, badges, counters ------------------------------------------------------------------------------------------------

    namespace {

        constexpr const char* kTabsHtml = R"(
<div id="Screen">
  <div id="Tabs" data-widget="segmented" data-bind="tab">
    <button id="TabHeroes" data-action="ShowTab" data-value="heroes" data-badge="badge.heroes">Heroes</button>
    <button id="TabShop" data-action="ShowTab" data-value="shop" data-badge="badge.shop" data-badge-kind="count">Shop</button>
  </div>
  <div id="Pages" data-widget="pages" data-bind="tab">
    <div id="heroes"><div id="Gold" data-counter="gold"></div></div>
    <div id="shop"><button id="Buy" data-action="Buy" data-icon="Star" data-counter="price" data-counter-time="0"></button></div>
  </div>
</div>)";

        constexpr const char* kTabsCss = R"(
#Screen { left: 0; top: 0; right: 0; bottom: 0 }
#Tabs { left: 0; top: 0; right: 0; bottom: auto; anchor: top; width: 100%; height: 64px; display: flex }
#Tabs button { flex: 1; height: 64px; -be-badge-color: var(--danger) }
#Pages { left: 0; top: 64px; right: 0; bottom: 0 }
#heroes, #shop { left: 0; top: 0; right: 0; bottom: 0 }
#Gold, #Buy { width: 200px; height: 64px }
)";

    }  // namespace

    TEST_F(UIWebTest, TabsBadgesAndCountersCompileToTheirElements) {
        const auto compiled = Compile(kTabsHtml, "#Tabs { display: flex } #Tabs button { -be-badge-color: var(--danger) }");
        ASSERT_FALSE(compiled->deserializeErrors) << compiled->xml.c_str();
        ASSERT_TRUE(compiled->report.issues.empty()) << compiled->report.issues[0].message.c_str();

        constexpr const char* kExpected = R"(<elements>
  <element type="UIPages" name="Pages" bind="tab">
    <children>
      <element type="UIElement" name="heroes">
        <children>
          <element type="UIElement" name="Gold">
            <components><component type="UITextComponent" text=""/><component type="UICounterComponent" bind="gold"/></components>
          </element>
        </children>
      </element>
      <element type="UIElement" name="shop">
        <children>
          <element type="UIElement" name="Buy" layout="Stack" direction="Horizontal" padding="8,0,0,0" spacing="6" crossAlign="Center">
            <components><component type="UIInputClicker" action="Buy"/></components>
            <children>
              <element type="UIElement" name="BuyIcon" height="50%" aspectRatio="1">
                <components><component type="UIImageComponent" sprite="Star"/></components>
              </element>
              <element type="UIElement" name="BuyCaption" flex="1" height="100%">
                <components>
                  <component type="UITextComponent" text="" align="Center" verticalAlign="Center" wrap="false"/>
                  <component type="UICounterComponent" bind="price" duration="0"/>
                </components>
              </element>
            </children>
          </element>
        </children>
      </element>
    </children>
  </element>
  <element type="UIElement" name="TabHeroes">
    <components>
      <component type="UITextComponent" text="Heroes" align="Center" verticalAlign="Center" wrap="false"/>
      <component type="UIInputClicker" action="ShowTab" value="heroes"/>
      <component type="UIBadgeComponent" bind="badge.heroes" color="@danger"/>
    </components>
  </element>
  <element type="UIElement" name="TabShop">
    <components>
      <component type="UITextComponent" text="Shop" align="Center" verticalAlign="Center" wrap="false"/>
      <component type="UIInputClicker" action="ShowTab" value="shop"/>
      <component type="UIBadgeComponent" bind="badge.shop" kind="Count" color="@danger"/>
    </components>
  </element>
</elements>)";
        pugi::xml_document reference;
        ASSERT_TRUE(reference.load_string(kExpected));
        for (pugi::xml_node element : reference.child("elements").children()) {
            ExpectSameAttributes(element, compiled->Find(element.attribute("name").as_string()));
        }

        ASSERT_TRUE(compiled->Element("Pages") != nullptr && compiled->Element("Pages")->AsPages() != nullptr);
        ASSERT_NE(compiled->Element("TabShop"), nullptr);
        const auto* badge = compiled->Element("TabShop")->GetComponent<UIBadgeComponent>();
        ASSERT_NE(badge, nullptr);
        EXPECT_EQ(badge->kind, UIBadgeKind::Count);
        ASSERT_NE(compiled->Element("BuyCaption"), nullptr);
        const auto* counter = compiled->Element("BuyCaption")->GetComponent<UICounterComponent>();
        ASSERT_NE(counter, nullptr);
        EXPECT_EQ(counter->duration, 0.0f);
    }

    TEST_F(UIWebTest, ABadgeAndACounterGoOnWhateverHasTheirPlace) {
        const auto compiled = Compile(R"(<div id="t" data-widget="toggle" data-badge="a" data-counter="n">T</div><div id="s" data-widget="slider" data-badge="b"></div><input id="i" data-badge="c">)"
                                      R"(<img id="m" src="Star" data-badge="d"><span id="l" data-counter="n" data-counter-time="2">0</span><div id="p" data-widget="progress" data-badge="e"></div>)");
        ASSERT_FALSE(compiled->deserializeErrors) << compiled->xml.c_str();
        ASSERT_TRUE(compiled->report.issues.empty()) << compiled->report.issues[0].message.c_str();
        for (const char* name : {"t", "s", "i", "m", "p"}) {
            EXPECT_FALSE(compiled->Component(name, "UIBadgeComponent").empty()) << name;
        }
        EXPECT_EQ(compiled->ComponentAttr("tCaption", "UICounterComponent", "bind"), "n") << "the text of a toggle is its caption's";
        EXPECT_TRUE(compiled->Component("t", "UICounterComponent").empty());
        EXPECT_EQ(compiled->ComponentAttr("l", "UICounterComponent", "duration"), "2");
        EXPECT_FALSE(compiled->xml.find("badgeBind") != String::npos || compiled->xml.find("counterBind") != String::npos) << compiled->xml.c_str();
    }

    TEST_F(UIWebTest, ATabbedScreenInHtmlPassesTheSizeMatrixOnEveryTab) {
        const auto compiled = Compile(kTabsHtml, kTabsCss);
        ASSERT_FALSE(compiled->deserializeErrors) << compiled->xml.c_str();
        ASSERT_TRUE(compiled->report.issues.empty()) << compiled->report.issues[0].message.c_str();
        LaidOut web(compiled->content);
        UILayoutValidatorOptions options;
        options.minTouchSize = CoreManager::GetUIEnvironment().GetSettings().minTouchSize;
        CoreManager::GetUIVars().Set("gold"_intern, 1234567);
        CoreManager::GetUIVars().Set("price"_intern, 500);
        const Pair<const char*, const char*> tabs[] = {{"heroes", "shop"}, {"shop", "heroes"}};
        for (const auto& [shown, hidden] : tabs) {
            CoreManager::GetUIVars().Set("tab"_intern, shown);
            const auto failures = ValidateOnMatrix(web.layout, options);
            EXPECT_TRUE(failures.empty()) << shown << ": " << DescribeMatrixFailures(failures).c_str();
            EXPECT_FALSE(web.Find(shown)->rect.IsEmpty()) << shown;
            EXPECT_TRUE(web.Find(hidden)->rect.IsEmpty()) << hidden;
        }
    }

    TEST_F(UIWebTest, AMisusedTabPageBadgeOrCounterIsReported) {
        const auto pages = Compile(R"(<div data-widget="pages"><div></div></div><button data-widget="pages">B</button>)");
        EXPECT_EQ(pages->IssuesMentioning("needs data-bind"), 1u);
        EXPECT_EQ(pages->IssuesMentioning("needs an id"), 1u);
        EXPECT_EQ(pages->IssuesMentioning("data-widget=\"pages\" on a <button> is left out"), 1u);
        const auto picture = Compile(R"(<div data-widget="pages" data-bind="t"></div>)", "div { background-image: url(Star) }");
        EXPECT_EQ(picture->IssuesMentioning("background-image is not drawn by data-widget=\"pages\""), 1u);

        const auto badge = Compile(R"(<div id="a" data-badge=""></div><div id="b" data-badge-kind="count"></div><div id="c" data-badge="x" data-badge-kind="star"></div><div id="d"></div>)",
                                   "#a, #d { -be-badge-color: red }");
        EXPECT_EQ(badge->IssuesMentioning("data-badge needs the name"), 1u);
        EXPECT_EQ(badge->IssuesMentioning("data-badge-kind only applies"), 1u);
        EXPECT_EQ(badge->IssuesMentioning("data-badge-kind=\"star\" is not supported"), 1u);
        EXPECT_EQ(badge->IssuesMentioning("-be-badge-color applies to an element with data-badge only"), 1u);
        for (const char* name : {"a", "b", "d"}) {
            EXPECT_TRUE(badge->Component(name, "UIBadgeComponent").empty()) << name;
        }
        EXPECT_FALSE(badge->HasComponentAttr("c", "UIBadgeComponent", "kind")) << "the default is kept";

        const auto counter = Compile(R"(<span id="e" data-counter=""></span><div id="t" data-counter-time="1"></div><span id="n" data-counter="x" data-counter-time="-1"></span>)");
        EXPECT_EQ(counter->IssuesMentioning("data-counter needs the name"), 1u);
        EXPECT_EQ(counter->IssuesMentioning("data-counter-time only applies"), 1u);
        EXPECT_EQ(counter->IssuesMentioning("data-counter-time=\"-1\" is not a number"), 1u);
        EXPECT_TRUE(counter->Component("e", "UICounterComponent").empty());
        EXPECT_FALSE(counter->HasComponentAttr("n", "UICounterComponent", "duration"));
    }

    TEST_F(UIWebTest, ACounterOnWhatHasNoTextIsReportedAndLeftOut) {
        const char* cases[] = {R"(<div id="x" data-counter="v"><div></div></div>)",
                               R"(<input id="x" data-counter="v">)",
                               R"(<img id="x" src="Star" data-counter="v">)",
                               R"(<div id="x" data-widget="slider" data-counter="v"></div>)",
                               R"h(<div id="x" data-counter="v" style="background-image: url(Star)"></div>)h",
                               R"(<div id="x" data-counter="v" style="overflow: auto"></div>)"};
        for (const char* html : cases) {
            const auto compiled = Compile(html);
            EXPECT_EQ(compiled->IssuesMentioning("data-counter needs an element with a text"), 1u) << html;
            EXPECT_TRUE(compiled->xml.find("UICounterComponent") == String::npos) << html << " -> " << compiled->xml.c_str();
        }
    }

    TEST_F(UIWebTest, ABadgeOrACounterWhereNoElementIsMadeIsReported) {
        const char* cases[] = {R"(<p>Gold <span data-counter="v"></span></p>)", R"(<button>Heroes<span data-badge="b"></span></button>)", R"(<body data-badge="b"><div></div></body>)",
                               R"(<div data-widget="slider"><span data-counter="v"></span></div>)"};
        for (const char* html : cases) {
            const auto compiled = Compile(html);
            EXPECT_EQ(compiled->IssuesMentioning("makes no element of its own"), 1u) << html;
        }
    }

    TEST_F(UIWebTest, ABadgeColorThatAVariantOrAStateWouldChangeIsReported) {
        const auto compiled =
            Compile(R"(<button id="b" data-badge="x">B</button>)", "#b { -be-badge-color: red } #b:hover { -be-badge-color: blue } @media (orientation: portrait) { #b { -be-badge-color: green } }");
        EXPECT_EQ(compiled->IssuesMentioning("@media changes 'badgeColor'"), 1u);
        EXPECT_EQ(compiled->IssuesMentioning("not 'badgeColor'"), 1u);
        EXPECT_EQ(compiled->ComponentAttr("b", "UIBadgeComponent", "color"), "255,0,0,255");
    }

    // ---- tables ----------------------------------------------------------------------------------------------------------------

    namespace {

        constexpr const char* kTableHtml = R"(
<div id="Scores" data-widget="table" data-bind="scores" data-sort="scoreSort" data-sort-action="SortScores" data-select="scoreRow">
  <div id="Header" class="row">
    <span id="name" data-sort-key="name">Name</span>
    <span id="score" data-resizable="false">Score</span>
  </div>
  <div id="Row" class="row" data-action="PickScore" data-value="$index">
    <span id="Name">{.name}</span>
    <span id="Points">{.score}</span>
  </div>
</div>)";

        constexpr const char* kTableCss = R"(
#Scores { height: 100%; display: flex; flex-direction: column; gap: 4px; overflow: auto; -be-scroll-bar: always; -be-thumb-color: #ff8800 }
.row    { display: flex; gap: 1px; height: 48px }
#name   { flex: 1; min-width: 160px }
#score  { width: 120px; max-width: 200px }
#name:checked, #Row:checked { background: #204060 })";

        constexpr const char* kTableXml = R"(<ui><elements>
  <element type="UITable" name="Scores" bind="scores" sortBind="scoreSort" sortAction="SortScores" selectionBind="scoreRow" height="100%" spacing="4" scrollBar="Always" thumbColor="255,136,0,255">
    <children>
      <element type="UIElement" name="Header" height="48" spacing="1">
        <children>
          <element type="UIElement" name="name" flex="1" minWidth="160" selectedColor="32,64,96,255">
            <components><component type="UITextComponent" text="Name"/><component type="UITableColumnComponent" sortKey="name"/></components>
          </element>
          <element type="UIElement" name="score" width="120" maxWidth="200">
            <components><component type="UITextComponent" text="Score"/><component type="UITableColumnComponent" resizable="false"/></components>
          </element>
        </children>
      </element>
      <element type="UIElement" name="Row" height="48" selectedColor="32,64,96,255">
        <components><component type="UIInputClicker" action="PickScore" value="$index"/></components>
        <children>
          <element type="UIElement" name="Name"><components><component type="UITextComponent" text="{.name}"/></components></element>
          <element type="UIElement" name="Points"><components><component type="UITextComponent" text="{.score}"/></components></element>
        </children>
      </element>
    </children>
  </element>
</elements></ui>)";

        /// Every reflected field of the screen, its components included
        String Written(UIScreenContent& content) {
            XmlSerializer serializer;
            content.Serialize(serializer);
            return serializer.SaveToString();
        }

    }  // namespace

    TEST_F(UIWebTest, ATableInHtmlAndCssIsTheTableOfTheXml) {
        const auto compiled = Compile(kTableHtml, kTableCss);
        ASSERT_FALSE(compiled->deserializeErrors) << compiled->xml.c_str();
        EXPECT_FALSE(compiled->report.HasIssues()) << compiled->report.issues[0].message.c_str() << " / " << compiled->xml.c_str();

        UIScreenContent expected = ReadXml(kTableXml);
        EXPECT_EQ(Written(expected), Written(compiled->content)) << compiled->xml.c_str();
    }

    TEST_F(UIWebTest, ATableInHtmlPassesTheSizeMatrix) {
        CoreManager::GetUIVars().Set("scores"_intern, 30);
        const auto compiled = Compile(kTableHtml, kTableCss);
        LaidOut web(compiled->content);
        web.At(1280.0f, 720.0f);
        const UITable* table = Require(compiled->Element("Scores")).AsTable();
        ASSERT_NE(table, nullptr);
        ASSERT_GT(Require(table->GetShownChildren()[1]->AsListView()).GetShownChildren().size(), 0u);

        UILayoutValidatorOptions options;
        options.minTouchSize = CoreManager::GetUIEnvironment().GetSettings().minTouchSize;
        const auto failures = ValidateOnMatrix(web.layout, options);
        EXPECT_TRUE(failures.empty()) << DescribeMatrixFailures(failures).c_str();
    }

    TEST_F(UIWebTest, ATableWithoutItsTwoRowsOfElementsIsReported) {
        const auto one = Compile(R"(<div data-widget="table"><div><div></div></div></div>)");
        EXPECT_EQ(one->IssuesMentioning("takes two elements"), 1u);
        const auto three = Compile(R"(<div data-widget="table"><div></div><div></div><div></div></div>)");
        EXPECT_EQ(three->IssuesMentioning("takes two elements"), 1u);
        const auto cells = Compile(R"(<div data-widget="table"><div><div></div><div></div></div><div><div></div></div></div>)");
        EXPECT_EQ(cells->IssuesMentioning("has 1 cells for the 2 columns"), 1u);
        const auto text = Compile(R"(<div data-widget="table"><div>Name</div><button>Row</button></div>)");
        EXPECT_EQ(text->IssuesMentioning("plain elements that hold one element per column"), 1u) << "the two share a line, so one entry";
    }

    TEST_F(UIWebTest, TableAttributesWhereNothingReadsThemAreReported) {
        const auto outside = Compile(R"(<div data-sort="s" data-sort-action="Sort" data-select="row"><span data-sort-key="a">A</span><span data-resizable="false">B</span></div>)");
        for (const char* attribute : {"data-sort only", "data-sort-action only", "data-select only", "data-sort-key only", "data-resizable only"}) {
            EXPECT_EQ(outside->IssuesMentioning(attribute), 1u) << attribute;
        }

        const auto inside = Compile(R"(<div data-widget="table"><div><span data-sort-key="a">A</span><span data-resizable="no">B</span></div>
<div data-value="$index"><span data-sort-key="b">{.a}</span><span>{.b}</span></div></div>)");
        EXPECT_EQ(inside->IssuesMentioning("needs data-sort-action on the table"), 1u);
        EXPECT_EQ(inside->IssuesMentioning("data-resizable=\"no\""), 1u);
        EXPECT_EQ(inside->IssuesMentioning("data-value of a row template needs data-action"), 1u);
        EXPECT_EQ(inside->IssuesMentioning("data-sort-key only applies to a header cell"), 1u);
        EXPECT_TRUE(inside->xml.find("UIInputClicker") == String::npos) << inside->xml.c_str();
    }

    TEST_F(UIWebTest, StylesATableCannotFollowAreReported) {
        constexpr const char* kHtml = R"(<div id="t" data-widget="table"><div id="head"><div id="a">A</div></div><div id="row"><div id="cell">{.a}</div></div></div>)";
        const auto issues = [kHtml](const char* css, const char* message) { return Compile(kHtml, css)->IssuesMentioning(message); };

        EXPECT_EQ(issues("#t { display: flex; padding: 4px }", "do not apply to data-widget=\"table\""), 1u);
        EXPECT_EQ(issues("#head { display: flex; align-items: center }", "do not apply to data-widget=\"table\""), 1u);
        EXPECT_EQ(issues("#row { display: flex; flex-direction: column }", "flex-direction: column does not apply"), 1u);
        EXPECT_EQ(issues("#row { display: flex; gap: 2px }", "gap on the row template"), 1u);
        EXPECT_EQ(issues("#cell { width: 90px }", "of a column are its header cell's"), 1u);
        EXPECT_EQ(issues("#t { -be-scroll-snap: start }", "-be-scroll-snap does not apply"), 1u);
        EXPECT_EQ(issues("#t { background-image: url(Star) }", "background-image is not drawn by data-widget=\"table\""), 1u);

        const auto sized = Compile(kHtml, "#a, #cell { width: 90px }");
        EXPECT_FALSE(sized->report.HasIssues()) << "one rule for a column and its cells: " << sized->report.issues[0].message.c_str();
        EXPECT_FALSE(sized->Has("cell", "width")) << sized->xml.c_str();
        EXPECT_EQ(sized->Attr("a", "width"), "90");
    }

    // ---- trees -----------------------------------------------------------------------------------------------------------------

    namespace {

        constexpr const char* kTreeHtml = R"(
<div id="Assets" data-widget="tree" data-bind="assets" data-select="assetSel" data-select-action="PickAsset" data-multi data-rename-action="RenameAsset" data-indent="24">
  <div id="Row">
    <img id="Icon" src="{.icon}">
    <div id="Caption">
      <span id="Title">{.name}</span>
      <input id="Field" data-bind="assetName" hidden>
    </div>
    <span id="Badge">{.badge}</span>
  </div>
</div>)";

        constexpr const char* kTreeCss = R"(
#Assets  { width: 100%; height: 100%; display: flex; flex-direction: column; gap: 2px; padding: 4px; overflow: auto; -be-scroll-bar: always; -be-thumb-color: #ff8800; color: #c8c8c8 }
#Row     { display: flex; height: 96px }
#Row:checked { background: #506eb4 }
#Icon    { width: 24px; height: 24px }
#Caption { flex: 1; height: 100% }
#Field   { width: 100%; height: 100%; background: #1e1e28 }
#Badge   { width: 40px; height: 100% })";

        constexpr const char* kTreeXml = R"(<ui><elements>
  <element type="UITreeView" name="Assets" bind="assets" selectionBind="assetSel" selectAction="PickAsset" multiSelect="true" renameAction="RenameAsset" indent="24" arrowColor="200,200,200,255" width="100%" height="100%" spacing="2" padding="4" scrollBar="Always" thumbColor="255,136,0,255">
    <children>
      <element type="UIElement" name="Row" height="96" layout="Stack" direction="Horizontal" selectedColor="80,110,180,255">
        <children>
          <element type="UIElement" name="Icon" width="24" height="24"><components><component type="UIImageComponent" sprite="{.icon}"/></components></element>
          <element type="UIElement" name="Caption" flex="1" height="100%">
            <children>
              <element type="UIElement" name="Title"><components><component type="UITextComponent" text="{.name}" textColor="200,200,200,255"/></components></element>
              <element type="UIElement" name="Field" visible="false" color="30,30,40,255" width="100%" height="100%">
                <components><component type="UIInputClicker"/><component type="UITextFieldComponent" bind="assetName" textColor="200,200,200,255"/></components>
              </element>
            </children>
          </element>
          <element type="UIElement" name="Badge" width="40" height="100%"><components><component type="UITextComponent" text="{.badge}" textColor="200,200,200,255"/></components></element>
        </children>
      </element>
    </children>
  </element>
</elements></ui>)";

    }  // namespace

    TEST_F(UIWebTest, ATreeInHtmlAndCssIsTheTreeOfTheXml) {
        const auto compiled = Compile(kTreeHtml, kTreeCss);
        ASSERT_FALSE(compiled->deserializeErrors) << compiled->xml.c_str();
        EXPECT_FALSE(compiled->report.HasIssues()) << compiled->report.issues[0].message.c_str() << " / " << compiled->xml.c_str();

        UIScreenContent expected = ReadXml(kTreeXml);
        EXPECT_EQ(Written(expected), Written(compiled->content)) << compiled->xml.c_str();
    }

    TEST_F(UIWebTest, ATreeInHtmlPassesTheSizeMatrix) {
        UIVars& vars = CoreManager::GetUIVars();
        vars.Set("assets"_intern, 3);
        vars.Set("assets.0"_intern, 2);
        const auto compiled = Compile(kTreeHtml, kTreeCss);
        UITreeView* tree = Require(compiled->Element("Assets")).AsTreeView();
        ASSERT_NE(tree, nullptr);
        tree->SetExpanded("0"_intern, true);
        LaidOut web(compiled->content);
        web.At(1280.0f, 720.0f);
        ASSERT_GT(tree->GetShownChildren().size(), 3u);

        UILayoutValidatorOptions options;
        options.minTouchSize = CoreManager::GetUIEnvironment().GetSettings().minTouchSize;
        const auto failures = ValidateOnMatrix(web.layout, options);
        EXPECT_TRUE(failures.empty()) << DescribeMatrixFailures(failures).c_str();
    }

    TEST_F(UIWebTest, AMisusedTreeIsReported) {
        const auto templates = Compile(R"(<div data-widget="tree"></div><div data-widget="tree"><div></div><div></div></div>)");
        EXPECT_EQ(templates->IssuesMentioning("needs an element inside it, the row template"), 1u);
        EXPECT_EQ(templates->IssuesMentioning("copies of its first element only, the row template"), 1u);
        EXPECT_EQ(templates->report.issues.size(), 2u);

        const auto text = Compile(R"(<div data-widget="tree"><span>{.name}</span></div>)");
        EXPECT_EQ(text->IssuesMentioning("the row template of data-widget=\"tree\" is a plain element"), 1u) << "its text would lie under the triangle";

        const auto outside = Compile(R"(<div data-widget="list" data-select="s" data-select-action="Pick" data-multi data-rename-action="Rename" data-indent="8"><div></div></div>)");
        for (const char* attribute : {"data-select only", "data-select-action only", "data-multi only", "data-rename-action only", "data-indent only"}) {
            EXPECT_EQ(outside->IssuesMentioning(attribute), 1u) << attribute;
        }

        const auto values = Compile(R"(<div id="t" data-widget="tree" data-indent="wide" data-multi="no"><div></div></div>)");
        EXPECT_EQ(values->IssuesMentioning("data-indent=\"wide\""), 1u);
        EXPECT_EQ(values->IssuesMentioning("data-multi=\"no\""), 1u);
        EXPECT_FALSE(values->Has("t", "indent"));
        const auto single = Compile(R"(<div id="t" data-widget="tree" data-multi="false"><div></div></div>)");
        EXPECT_FALSE(single->report.HasIssues());
        EXPECT_FALSE(single->Has("t", "multiSelect"));
    }

    TEST_F(UIWebTest, StylesATreeCannotFollowAreReported) {
        constexpr const char* kHtml = R"(<div id="t" data-widget="tree"><div></div></div>)";
        for (const char* css : {"#t { display: flex; flex-direction: row }", "#t { display: flex; flex-direction: column; flex-wrap: wrap }", "#t { display: flex; align-items: center }"}) {
            const auto compiled = Compile(kHtml, css);
            EXPECT_EQ(compiled->IssuesMentioning("do not apply to data-widget=\"tree\""), 1u) << css;
            EXPECT_FALSE(compiled->Has("t", "wrapChildren") || compiled->Has("t", "crossAlign") || compiled->Has("t", "direction")) << compiled->xml.c_str();
        }
        const auto sideways = Compile(kHtml, "#t { overflow-x: auto }");
        EXPECT_EQ(sideways->IssuesMentioning("scrolls down only"), 1u);
        EXPECT_FALSE(sideways->Has("t", "scrollAxis")) << sideways->xml.c_str();
        EXPECT_FALSE(Compile(kHtml, "#t { display: flex; gap: 2px; overflow: auto }")->report.HasIssues()) << "both axes of `overflow` and the row of `display: flex` ask for nothing";
    }

}  // namespace BECore::Tests
