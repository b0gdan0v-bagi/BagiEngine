#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/PropertyVisitorDispatch.h>
#include <BECore/Reflection/TypeRegistry.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Text/FontAtlasLibrary.h>
#include <BECore/UI/UIBadgeComponent.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/UI/UIChartComponent.h>
#include <BECore/UI/UIDropdown.h>
#include <BECore/UI/UIImageComponent.h>
#include <BECore/UI/UIInputClicker.h>
#include <BECore/UI/UIPanel.h>
#include <BECore/UI/UIProgressBar.h>
#include <BECore/UI/UIScrollView.h>
#include <BECore/UI/UISliderComponent.h>
#include <BECore/UI/UISwitchComponent.h>
#include <BECore/UI/UITextComponent.h>
#include <BECore/UI/UITextFieldComponent.h>
#include <BECore/UI/UIThemes.h>
#include <BECore/UI/UITouchStickComponent.h>
#include <BECore/UI/UITreeView.h>
#include <BECore/UI/UIVars.h>
#include <BECore/UI/UIWindowLayer.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <Common/UITestSupport.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr Color kLightPanel{240, 240, 230, 255};
        constexpr Color kDarkPanel{30, 32, 40, 255};
        constexpr Color kLightHover{200, 220, 255, 255};
        constexpr Color kDarkHover{60, 70, 110, 255};
        constexpr Color kLightLine{10, 20, 30, 255};
        constexpr Color kDarkLine{210, 220, 230, 255};
        constexpr Color kLightShadow{0, 0, 0, 120};
        constexpr Color kDarkShadow{0, 0, 0, 220};

        // A Screen canvas in window pixels (output 800 x 600, scale 1). Plate (10, 10, 100 x 40) is filled by a token; Hovered and Twin (10, 60 and 10, 110) are buttons (elements with a clicker)
        // whose hover fill is a token and the same colour written out; Bar and Switch (300, 10 and 300, 60) are a bar and a switch with token colours; Menu (10, 160) is a dropdown whose options (its
        // popup) have a token fill; Hidden is not shown; Ghost has a token the table lacks
        constexpr const char* kThemeScreenXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Hud" layer="10"><components>
      <component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize">
        <elements>
          <element type="UIElement" name="Plate" x="10" y="10" width="100" height="40" color="@panel"/>
          <element type="UIElement" name="Hovered" x="10" y="60" width="100" height="40" color="@panel" hoverColor="@hover"><components><component type="UIInputClicker"/></components></element>
          <element type="UIElement" name="Twin" x="10" y="110" width="100" height="40" color="240,240,230,255" hoverColor="200,220,255,255"><components><component type="UIInputClicker"/></components></element>
          <element type="UIDropdown" name="Menu" bind="menu" x="10" y="160" width="100" height="40" optionHeight="40" color="@panel">
            <components><component type="UITextComponent" verticalAlign="Center" wrap="false" fadeWhenDisabled="true"/></components>
            <children>
              <element type="UIElement" name="OptionA" color="@panel"><components><component type="UIInputClicker" value="a"/></components></element>
            </children>
          </element>
          <element type="UIElement" name="Hidden" x="150" y="10" width="40" height="40" color="@panel" visible="false"/>
          <element type="UIElement" name="Ghost" x="150" y="60" width="40" height="40" color="@nowhere"/>
          <element type="UIProgressBar" name="Bar" bind="barValue" minValue="0" maxValue="1" x="300" y="10" width="100" height="20" trackColor="@panel" fillColor="@hover"/>
          <element type="UIElement" name="Switch" x="300" y="60" width="100" height="40">
            <components><component type="UISwitchComponent" trackColor="@panel" fillColor="@hover" thumbColor="@line"/></components>
          </element>
        </elements>
      </component>
    </components></node>
  </nodes></scene>
</scenes></SceneManager>)";

        /// An inspector that edits the green channel of every colour it meets (the field "g" of a compound) and nothing else
        class GreenEditor : public IPropertyVisitor {
        public:
            explicit GreenEditor(bool editing) : _editing(editing) {}

            bool Visit(StringView name, uint8_t& value) override {
                if (_editing && name == "g") {
                    value = kEditedGreen;
                    return true;
                }
                return false;
            }
            bool Visit(StringView, bool&) override {
                return false;
            }
            bool Visit(StringView, int8_t&) override {
                return false;
            }
            bool Visit(StringView, int16_t&) override {
                return false;
            }
            bool Visit(StringView, uint16_t&) override {
                return false;
            }
            bool Visit(StringView, int32_t&) override {
                return false;
            }
            bool Visit(StringView, uint32_t&) override {
                return false;
            }
            bool Visit(StringView, int64_t&) override {
                return false;
            }
            bool Visit(StringView, uint64_t&) override {
                return false;
            }
            bool Visit(StringView, float&) override {
                return false;
            }
            bool Visit(StringView, double&) override {
                return false;
            }
            bool Visit(StringView, PoolString&) override {
                return false;
            }
            bool Visit(StringView, String&) override {
                return false;
            }

            static constexpr uint8_t kEditedGreen = 77;

            [[nodiscard]] bool IsEditing() const {
                return _editing;
            }

        private:
            bool _editing;
        };

        /// An element that counts how often its colours are resolved
        class CountingElement : public UIElement {
        public:
            int applied = 0;

        protected:
            void ApplyTheme(UIThemes& themes) override {
                ++applied;
                UIElement::ApplyTheme(themes);
            }
        };

    }  // namespace

    class UIThemeResolveTest : public UISceneFixture {
    protected:
        void SetUp() override {
            UISceneFixture::SetUp();
            UIThemes& themes = CoreManager::GetUIThemes();
            themes.Set("light"_intern, "panel", kLightPanel);
            themes.Set("light"_intern, "hover", kLightHover);
            themes.Set("light"_intern, "line", kLightLine);
            themes.Set("light"_intern, "shadow", kLightShadow);
            themes.Set("dark"_intern, "panel", kDarkPanel);
            themes.Set("dark"_intern, "hover", kDarkHover);
            themes.Set("dark"_intern, "line", kDarkLine);
            themes.Set("dark"_intern, "shadow", kDarkShadow);

            CoreManager::GetUIVars().Set("barValue"_intern, 0.5f);

            ASSERT_NO_FATAL_FAILURE(LoadScene(kThemeScreenXml));
            ASSERT_TRUE(_canvas);
        }

        void TearDown() override {
            CoreManager::GetUIThemes().Clear();
            UISceneFixture::TearDown();
        }

        template <typename T = UIElement>
        T& Get(const char* name) const {
            UIElement* element = _canvas->GetRoot().FindByName(PoolString::Intern(name));
            EXPECT_NE(element, nullptr) << name;
            T* typed = element ? element->Cast<T>() : nullptr;
            EXPECT_NE(typed, nullptr) << name << " is not the expected type";
            return Require(typed);
        }

        /// The colour of the rect the last draw filled at (@p x, @p y); the alpha 0 colour when none was
        [[nodiscard]] Color FillAt(float x, float y) const {
            for (const DrawCall& call : _renderer->calls) {
                if (call.kind == DrawKind::Rect && call.rect.x == x && call.rect.y == y) {
                    return call.color;
                }
            }
            return {};
        }

        /// Whether the last draw filled some rect with @p color
        [[nodiscard]] bool HasFill(const Color& color) const {
            return std::any_of(_renderer->calls.begin(), _renderer->calls.end(), [&color](const DrawCall& call) { return call.kind == DrawKind::Rect && ColorsEqual(call.color, color); });
        }

        static void ExpectColor(const Color& actual, const Color& expected) {
            EXPECT_TRUE(ColorsEqual(actual, expected)) << "got " << int(actual.r) << "," << int(actual.g) << "," << int(actual.b) << "," << int(actual.a);
        }
    };

    TEST_F(UIThemeResolveTest, ATokenFillIsDrawnInTheCurrentThemeAndFollowsASwitch) {
        Draw();
        ExpectColor(FillAt(10.0f, 10.0f), kLightPanel);

        ASSERT_TRUE(CoreManager::GetUIThemes().SetTheme("dark"_intern));
        Draw();  // no tree edit, no Invalidate()
        ExpectColor(FillAt(10.0f, 10.0f), kDarkPanel);

        ASSERT_TRUE(CoreManager::GetUIThemes().SetTheme("light"_intern));
        Draw();
        ExpectColor(FillAt(10.0f, 10.0f), kLightPanel);
    }

    TEST_F(UIThemeResolveTest, ASteadyFrameResolvesNothing) {
        auto counter = New<CountingElement>();
        counter->name = "Counter"_intern;
        counter->color = UIColor::FromToken("panel"_intern);
        _canvas->GetRoot().children.push_back(counter);
        _canvas->Invalidate();

        Draw();
        EXPECT_EQ(counter->applied, 1);
        Draw();
        Draw();
        EXPECT_EQ(counter->applied, 1) << "the table did not move";

        CoreManager::GetUIThemes().SetTheme("dark"_intern);
        Draw();
        EXPECT_EQ(counter->applied, 2);
        Draw();
        EXPECT_EQ(counter->applied, 2);

        // A colour that changes while the active theme stays the same moves the version too
        CoreManager::GetUIThemes().Set("dark"_intern, "panel", {1, 2, 3, 255});
        Draw();
        EXPECT_EQ(counter->applied, 3);
        ExpectColor(counter->color, {1, 2, 3, 255});
    }

    TEST_F(UIThemeResolveTest, AHoverTokenShiftsLikeALiteralOne) {
        Get("Hovered").hovered = true;
        Get("Twin").hovered = true;
        Draw();
        const Color token = FillAt(10.0f, 60.0f);
        const Color literal = FillAt(10.0f, 110.0f);
        ASSERT_GT(token.a, 0);
        ExpectColor(token, literal);
        ExpectColor(token, kLightHover);

        CoreManager::GetUIThemes().SetTheme("dark"_intern);
        Draw();
        ExpectColor(FillAt(10.0f, 60.0f), kDarkHover);
    }

    TEST_F(UIThemeResolveTest, AnUnknownTokenIsMagentaAndRecordedOnce) {
        Draw();
        ExpectColor(FillAt(150.0f, 60.0f), kMissingTokenColor);
        ASSERT_EQ(CoreManager::GetUIThemes().GetMissing().size(), 1u);
        EXPECT_EQ(CoreManager::GetUIThemes().GetMissing().front(), "nowhere"_intern);

        CoreManager::GetUIThemes().SetTheme("dark"_intern);
        Draw();
        ExpectColor(FillAt(150.0f, 60.0f), kMissingTokenColor);
        EXPECT_EQ(CoreManager::GetUIThemes().GetMissing().size(), 1u) << "once per token, not once per resolve";
    }

    TEST_F(UIThemeResolveTest, ATokenAssignedInCodeNeedsResetThemeAndThenShows) {
        UIElement& plate = Get("Plate");
        Draw();
        ExpectColor(FillAt(10.0f, 10.0f), kLightPanel);

        plate.color = UIColor::FromToken("line"_intern);
        Draw();
        EXPECT_FALSE(plate.color.a > 0) << "the channels of the new token are not resolved until the stamp is reset";

        plate.ResetTheme();
        Draw();
        ExpectColor(FillAt(10.0f, 10.0f), kLightLine);
    }

    TEST_F(UIThemeResolveTest, AnElementAddedAfterTheSwitchIsDrawnRightOnItsFirstDraw) {
        Draw();
        CoreManager::GetUIThemes().SetTheme("dark"_intern);

        auto late = _canvas->GetRoot().AddChild("Late"_intern);
        late->style.rect.x = UILength::Px(300.0f);
        late->style.rect.y = UILength::Px(10.0f);
        late->style.rect.width = UILength::Px(40.0f);
        late->style.rect.height = UILength::Px(40.0f);
        late->color = UIColor::FromToken("panel"_intern);
        _canvas->Invalidate();

        Draw();
        ExpectColor(FillAt(300.0f, 10.0f), kDarkPanel);
    }

    TEST_F(UIThemeResolveTest, ASelectedButtonTakesTheAccentOfItsCaptionChildInTheCurrentThemeAtOnce) {
        auto button = _canvas->GetRoot().AddChild("Chosen"_intern);
        button->style.rect.x = UILength::Px(300.0f);
        button->style.rect.y = UILength::Px(120.0f);
        button->style.rect.width = UILength::Px(100.0f);
        button->style.rect.height = UILength::Px(40.0f);
        button->color = {1, 2, 3, 255};
        button->selected = true;
        button->AddComponent<UIInputClicker>();
        auto caption = button->AddChild("Caption"_intern);
        caption->AddComponent<UITextComponent>().textColor = UIColor::FromToken("line"_intern);
        _canvas->Invalidate();

        const float barY = 160.0f - UIStateLook::kSelectedBarHeight;
        Draw();
        ExpectColor(FillAt(300.0f, barY), kLightLine);

        ASSERT_TRUE(CoreManager::GetUIThemes().SetTheme("dark"_intern));
        Draw();
        ExpectColor(FillAt(300.0f, barY), kDarkLine);
    }

    TEST_F(UIThemeResolveTest, AHiddenElementResolvesWhenItIsShown) {
        Draw();
        EXPECT_EQ(FillAt(150.0f, 10.0f).a, 0) << "hidden, not drawn";
        ASSERT_TRUE(CoreManager::GetUIThemes().SetTheme("dark"_intern));
        Draw();
        EXPECT_EQ(Get("Hidden").color.a, 0) << "a hidden element is not resolved: nothing draws it";

        ASSERT_TRUE(_canvas->SetElementVisible("Hidden"_intern, true));
        Draw();
        ExpectColor(FillAt(150.0f, 10.0f), kDarkPanel);
    }

    TEST_F(UIThemeResolveTest, ThePopupChildrenOfAnOpenDropdownResolveToo) {
        Draw();
        auto& menu = Get<UIDropdown>("Menu");
        UIElement& option = Get("OptionA");
        menu.Open();
        CoreManager::GetUIThemes().SetTheme("dark"_intern);
        Draw();
        ASSERT_TRUE(menu.IsPopupOpen());
        ExpectColor(option.color, kDarkPanel);
        ExpectColor(FillAt(option.rect.x, option.rect.y), kDarkPanel);
    }

    TEST_F(UIThemeResolveTest, TheColoursOfTheBoxAreResolvedIncludingShadowAndGlow) {
        UIElement element;
        element.box.borderColor = UIColor::FromToken("line"_intern);
        element.box.gradientColor = UIColor::FromToken("panel"_intern);
        element.box.highlight = UIColor::FromToken("hover"_intern);
        element.box.shadowColorToken = "shadow"_intern;
        element.box.glowColorToken = "line"_intern;
        element.hoverColor = UIColor::FromToken("hover"_intern);
        element.pressedColor = UIColor::FromToken("line"_intern);
        element.disabledColor = UIColor::FromToken("panel"_intern);
        element.selectedColor = UIColor::FromToken("shadow"_intern);

        UIThemes& themes = CoreManager::GetUIThemes();
        element.ResolveTheme(themes);
        ExpectColor(element.box.borderColor, kLightLine);
        ExpectColor(element.box.gradientColor, kLightPanel);
        ExpectColor(element.box.highlight, kLightHover);
        ExpectColor(element.box.shadow.color, kLightShadow);
        ExpectColor(element.box.glow.color, kLightLine);
        ExpectColor(element.hoverColor, kLightHover);
        ExpectColor(element.pressedColor, kLightLine);
        ExpectColor(element.disabledColor, kLightPanel);
        ExpectColor(element.selectedColor, kLightShadow);

        themes.SetTheme("dark"_intern);
        element.ResolveTheme(themes);
        ExpectColor(element.box.borderColor, kDarkLine);
        ExpectColor(element.box.shadow.color, kDarkShadow);
        ExpectColor(element.box.glow.color, kDarkLine);
        EXPECT_TRUE(element.box.shadowColorToken == "shadow"_intern) << "the token stays, so the next switch resolves again";
    }

    TEST_F(UIThemeResolveTest, ALiteralColourIsNeverTouchedByAResolve) {
        UIElement element;
        element.color = Color{1, 2, 3, 4};
        element.box.shadow.color = Color{5, 6, 7, 8};
        element.ResolveTheme(CoreManager::GetUIThemes());
        ExpectColor(element.color, {1, 2, 3, 4});
        ExpectColor(element.box.shadow.color, {5, 6, 7, 8});
        EXPECT_TRUE(CoreManager::GetUIThemes().GetMissing().empty());
    }

    TEST_F(UIThemeResolveTest, AnInspectorEditOfAColourDropsItsTokenAndALookDoesNot) {
        UIColor color = UIColor::FromToken("panel"_intern);
        GreenEditor looking(false);
        EXPECT_FALSE(PropVisit::Visit(looking, color, "color"));
        EXPECT_TRUE(color.HasToken());

        GreenEditor editing(true);
        EXPECT_TRUE(PropVisit::Visit(editing, color, "color"));
        EXPECT_FALSE(color.HasToken()) << "an edit makes it a literal colour: the token would overwrite it at the next switch";
        EXPECT_EQ(color.g, GreenEditor::kEditedGreen);
    }

    // This file includes PropertyVisitorDispatch.h before any UI header on purpose: an element has to find the rule of its colour in that order too
    TEST_F(UIThemeResolveTest, AnInspectorEditOfAColourInAContainerDropsItsToken) {
        const UIColor token = UIColor::FromToken("panel"_intern);
        Vector<UIColor> list{token, token};
        Optional<UIColor> optional = token;
        Map<String, UIColor> map;
        map["key"] = token;
        Variant<std::monostate, UIColor> variant = token;

        const auto visit = [&](GreenEditor& editor) {
            EXPECT_EQ(PropVisit::Visit(editor, list, "list"), editor.IsEditing()) << "Vector";
            EXPECT_EQ(PropVisit::Visit(editor, optional, "optional"), editor.IsEditing()) << "Optional";
            EXPECT_EQ(PropVisit::Visit(editor, map, "map"), editor.IsEditing()) << "Map";
            EXPECT_EQ(PropVisit::Visit(editor, variant, "variant"), editor.IsEditing()) << "Variant";
        };
        const auto elements = [&] { return Array<const UIColor*, 5>{&list[0], &list[1], &*optional, &map["key"], &std::get<UIColor>(variant)}; };

        GreenEditor looking(false);
        visit(looking);
        for (const UIColor* color : elements()) {
            EXPECT_TRUE(*color == token);
        }

        GreenEditor editing(true);
        visit(editing);
        for (const UIColor* color : elements()) {
            EXPECT_FALSE(color->HasToken());
            EXPECT_EQ(color->g, GreenEditor::kEditedGreen);
        }
    }

    TEST_F(UIThemeResolveTest, TheInspectorOfAnElementDropsTheTokensItEdits) {
        UIElement element;
        element.color = UIColor::FromToken("panel"_intern);
        element.box.shadowColorToken = "shadow"_intern;
        element.box.borderColor = UIColor::FromToken("line"_intern);

        GreenEditor looking(false);
        EXPECT_FALSE(element.AcceptPropertyVisitor(looking));
        EXPECT_TRUE(element.color.HasToken());
        EXPECT_FALSE(element.box.shadowColorToken.Empty());

        GreenEditor editing(true);
        EXPECT_TRUE(element.AcceptPropertyVisitor(editing));
        EXPECT_FALSE(element.color.HasToken());
        EXPECT_FALSE(element.box.borderColor.HasToken());
        EXPECT_TRUE(element.box.shadowColorToken.Empty());

        element.ResolveTheme(CoreManager::GetUIThemes());
        EXPECT_EQ(element.color.g, GreenEditor::kEditedGreen) << "the edit survives the resolve";
    }

    TEST_F(UIThemeResolveTest, ThePartsOfAProgressBarAndASwitchFollowTheTheme) {
        Draw();
        EXPECT_TRUE(HasFill(kLightHover)) << "the filled part of the bar";
        EXPECT_TRUE(HasFill(kLightLine)) << "the thumb of the switch";
        EXPECT_FALSE(HasFill(kDarkHover));
        EXPECT_FALSE(HasFill(kDarkLine));

        CoreManager::GetUIThemes().SetTheme("dark"_intern);
        Draw();
        EXPECT_TRUE(HasFill(kDarkHover));
        EXPECT_TRUE(HasFill(kDarkLine));
        EXPECT_FALSE(HasFill(kLightHover));
        EXPECT_FALSE(HasFill(kLightLine));
    }

    namespace {

        /// One colour attribute of a control and how to read the channels it ends up in
        struct ColorField {
            const char* attribute;
            const char* prefix;                            ///< what the attribute holds before the colour: the colour inside `shadow`, `textOutline`, ... follows other numbers
            std::function<const Color&(UIElement&)> read;  //-NoStd: the field table is copied through initializer lists and Join, so the reader must be copyable
        };

        /// A control type, the component it carries (null: the attributes are the control's own) and the colour attributes of that
        struct ControlColors {
            const char* type;
            const char* component;
            Vector<ColorField> fields;
        };

        template <typename T>
        ColorField Field(const char* attribute, UIColor T::* member) {
            return {attribute, "", [member](UIElement& element) -> const Color& { return static_cast<T&>(element).*member; }};
        }

        template <typename C>
        ColorField OfComponent(const char* attribute, UIColor C::* member) {
            return {attribute, "", [member](UIElement& element) -> const Color& { return Require(element.GetComponent<C>()).*member; }};
        }

        template <typename C>
        ColorField EffectOfComponent(const char* attribute, const char* prefix, UIColor UITextEffects::* member) {
            return {attribute, prefix, [member](UIElement& element) -> const Color& { return Require(element.GetComponent<C>()).textEffects.*member; }};
        }

        // The attributes of every element: its fills and the colours of its box
        Vector<ColorField> ElementColors() {
            return {Field<UIElement>("color", &UIElement::color),
                    Field<UIElement>("hoverColor", &UIElement::hoverColor),
                    Field<UIElement>("pressedColor", &UIElement::pressedColor),
                    Field<UIElement>("disabledColor", &UIElement::disabledColor),
                    Field<UIElement>("selectedColor", &UIElement::selectedColor),
                    {"borderColor", "", [](UIElement& element) -> const Color& { return element.box.borderColor; }},
                    {"gradientColor", "", [](UIElement& element) -> const Color& { return element.box.gradientColor; }},
                    {"highlight", "", [](UIElement& element) -> const Color& { return element.box.highlight; }},
                    {"shadow", "1,2,3,0,", [](UIElement& element) -> const Color& { return element.box.shadow.color; }},
                    {"glow", "0,0,5,0,", [](UIElement& element) -> const Color& { return element.box.glow.color; }}};
        }

        template <typename... Parts>
        Vector<ColorField> Join(Vector<ColorField> first, Parts... rest) {
            (first.insert(first.end(), rest.begin(), rest.end()), ...);
            return first;
        }

        // THE LIST OF COLOUR FIELDS. A UIColor field of a control or a component that is not here fails TheListNamesEveryColourFieldOfTheControls; a new colour inside
        // UIBoxStyle or UITextEffects (opaque to the type registry) is checked only once it is added here
        Vector<ControlColors> AllControlColors() {
            return {
                {"UIElement", nullptr, ElementColors()},
                {"UIStack", nullptr, ElementColors()},
                {"UISegmented", nullptr, ElementColors()},
                {"UIPages", nullptr, ElementColors()},
                {"UIScrollView", nullptr, Join(ElementColors(), Vector<ColorField>{Field<UIScrollView>("thumbColor", &UIScrollView::thumbColor)})},
                {"UIPanel", nullptr, Join(ElementColors(), Vector<ColorField>{Field<UIPanel>("spriteTint", &UIPanel::spriteTint)})},
                {"UIProgressBar", nullptr,
                 Join(ElementColors(), Vector<ColorField>{Field<UIProgressBar>("trackColor", &UIProgressBar::trackColor), Field<UIProgressBar>("fillColor", &UIProgressBar::fillColor)})},
                {"UITreeView", nullptr, Join(ElementColors(), Vector<ColorField>{Field<UITreeView>("thumbColor", &UITreeView::thumbColor), Field<UITreeView>("arrowColor", &UITreeView::arrowColor)})},
                // The header text is a UITextComponent (the rows below)
                {"UIDropdown", nullptr, Join(ElementColors(), Vector<ColorField>{Field<UIDropdown>("arrowColor", &UIDropdown::arrowColor)})},
                {"UIWindowLayer", nullptr, Join(ElementColors(), Vector<ColorField>{Field<UIWindowLayer>("dimColor", &UIWindowLayer::dimColor)})},
                {"UIElement",
                 "UIImageComponent",
                 {OfComponent<UIImageComponent>("tint", &UIImageComponent::tint), OfComponent<UIImageComponent>("hoverTint", &UIImageComponent::hoverTint),
                  OfComponent<UIImageComponent>("pressedTint", &UIImageComponent::pressedTint), OfComponent<UIImageComponent>("disabledTint", &UIImageComponent::disabledTint)}},
                {"UIElement",
                 "UITextComponent",
                 {OfComponent<UITextComponent>("textColor", &UITextComponent::textColor), OfComponent<UITextComponent>("hoverTextColor", &UITextComponent::hoverTextColor),
                  OfComponent<UITextComponent>("pressedTextColor", &UITextComponent::pressedTextColor), OfComponent<UITextComponent>("disabledTextColor", &UITextComponent::disabledTextColor),
                  OfComponent<UITextComponent>("selectedTextColor", &UITextComponent::selectedTextColor), EffectOfComponent<UITextComponent>("textOutline", "2,", &UITextEffects::outlineColor),
                  EffectOfComponent<UITextComponent>("textShadow", "1,1,", &UITextEffects::shadowColor)}},
                {"UIElement",
                 "UISwitchComponent",
                 {OfComponent<UISwitchComponent>("trackColor", &UISwitchComponent::trackColor), OfComponent<UISwitchComponent>("fillColor", &UISwitchComponent::fillColor),
                  OfComponent<UISwitchComponent>("thumbColor", &UISwitchComponent::thumbColor)}},
                {"UIElement",
                 "UISliderComponent",
                 {OfComponent<UISliderComponent>("trackColor", &UISliderComponent::trackColor), OfComponent<UISliderComponent>("fillColor", &UISliderComponent::fillColor),
                  OfComponent<UISliderComponent>("thumbColor", &UISliderComponent::thumbColor)}},
                {"UIElement",
                 "UITouchStickComponent",
                 {OfComponent<UITouchStickComponent>("baseColor", &UITouchStickComponent::baseColor), OfComponent<UITouchStickComponent>("knobColor", &UITouchStickComponent::knobColor)}},
                {"UIElement",
                 "UITextFieldComponent",
                 {OfComponent<UITextFieldComponent>("textColor", &UITextFieldComponent::textColor), OfComponent<UITextFieldComponent>("placeholderColor", &UITextFieldComponent::placeholderColor),
                  OfComponent<UITextFieldComponent>("selectionColor", &UITextFieldComponent::selectionColor), OfComponent<UITextFieldComponent>("caretColor", &UITextFieldComponent::caretColor),
                  OfComponent<UITextFieldComponent>("focusColor", &UITextFieldComponent::focusColor)}},
                {"UIElement",
                 "UIChartComponent",
                 {OfComponent<UIChartComponent>("axisColor", &UIChartComponent::axisColor), OfComponent<UIChartComponent>("gridColor", &UIChartComponent::gridColor),
                  OfComponent<UIChartComponent>("textColor", &UIChartComponent::textColor), OfComponent<UIChartComponent>("lowColor", &UIChartComponent::lowColor),
                  OfComponent<UIChartComponent>("highColor", &UIChartComponent::highColor)}},
                {"UIElement", "UIBadgeComponent", {OfComponent<UIBadgeComponent>("color", &UIBadgeComponent::color), OfComponent<UIBadgeComponent>("textColor", &UIBadgeComponent::textColor)}},
            };
        }

        constexpr int kTableTokens = 64;  // more than any control has colour attributes

        Color TableColor(int token, bool second) {
            return {static_cast<unsigned char>(token + 1), static_cast<unsigned char>(second ? 200 : 100), static_cast<unsigned char>(second ? 50 : 150), 255};
        }

    }  // namespace

    TEST_F(UIThemeResolveTest, EveryColourFieldOfEveryControlResolvesItsOwnToken) {
        UIThemes& themes = CoreManager::GetUIThemes();
        themes.Clear();  // a table of numbered tokens, a different colour in each of two themes
        for (int i = 0; i < kTableTokens; ++i) {
            const String name = Format("t{}", i);
            themes.Set("first"_intern, StringView(name), TableColor(i, false));
            themes.Set("second"_intern, StringView(name), TableColor(i, true));
        }
        ASSERT_TRUE(themes.SetTheme("first"_intern));

        for (const ControlColors& control : AllControlColors()) {
            ASSERT_LE(control.fields.size(), static_cast<size_t>(kTableTokens));
            String attributes;
            for (size_t i = 0; i < control.fields.size(); ++i) {
                const ColorField& field = control.fields[i];
                const String value = Format("{}@t{}", field.prefix, i);
                attributes += Format(" {}=\"{}\"", field.attribute, value);
            }
            const String where = Format("{}{}{}", control.type, control.component ? " + " : "", control.component ? control.component : "");
            const String xml = control.component
                                   ? Format("<root><element type=\"{}\"><components><component type=\"{}\"{}/></components></element></root>", control.type, control.component, attributes)
                                   : Format("<root><element type=\"{}\"{}/></root>", control.type, attributes);

            XmlDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromString(StringView(xml))) << where.c_str();
            auto element = AbstractFactory<UIElement>::GetInstance().Create(control.type);
            ASSERT_TRUE(element) << where.c_str();
            ASSERT_TRUE(deserializer.BeginObject("element"));
            element->Deserialize(deserializer);
            deserializer.EndObject();
            ASSERT_FALSE(deserializer.HasErrors()) << where.c_str() << ": " << xml.c_str();

            for (const bool second : {false, true}) {
                ASSERT_TRUE(themes.SetTheme(second ? "second"_intern.ToPoolString() : "first"_intern.ToPoolString()));
                element->ResolveTheme(themes);
                for (size_t i = 0; i < control.fields.size(); ++i) {
                    const Color expected = TableColor(static_cast<int>(i), second);
                    const Color actual = control.fields[i].read(*element);
                    EXPECT_TRUE(ColorsEqual(actual, expected)) << where.c_str() << "." << control.fields[i].attribute << " in theme " << (second ? "second" : "first") << ": got " << int(actual.r)
                                                               << "," << int(actual.g) << "," << int(actual.b) << "," << int(actual.a);
                }
            }
        }
        EXPECT_TRUE(themes.GetMissing().empty());
    }

    TEST_F(UIThemeResolveTest, TheListNamesEveryColourFieldOfTheControls) {
        Vector<String> listed;
        for (const ControlColors& control : AllControlColors()) {
            for (const ColorField& field : control.fields) {
                listed.push_back(Format("{}.{}", control.component ? control.component : control.type, field.attribute));
            }
        }
        const TypeRegistry& registry = TypeRegistry::GetInstance();
        String missing;
        size_t found = 0;
        for (const uint64_t baseHash : {UIElement::GetStaticTypeMeta().typeHash, UIComponent::GetStaticTypeMeta().typeHash}) {
            const TypeInfo* base = registry.Find(baseHash);
            ASSERT_NE(base, nullptr);
            Vector<const TypeInfo*> types = registry.Derived(*base, true);
            types.push_back(base);
            for (const TypeInfo* type : types) {
                // The probes of UIComponentTest are no control: their colour is a mark that test reads, never a themed look
                if (type->Name() == "UITestProbe" || type->Name() == "UITestOther") {
                    continue;
                }
                for (const FieldRef& ref : registry.AllFields(*type)) {
                    if (ref.owner != type || !SameType(*ref.field->type, DescribeType<UIColor>())) {
                        continue;  // a parent's field is counted at the parent
                    }
                    ++found;
                    const String name = Format("{}.{}", type->Name(), ref.field->name);
                    if (std::find(listed.begin(), listed.end(), name) == listed.end()) {
                        missing += Format("{} ", name);
                    }
                }
            }
        }
        EXPECT_GT(found, 20u) << "the walk found the colour fields at all";
        EXPECT_TRUE(missing.empty()) << "colour fields the list does not resolve: " << missing.c_str();
    }

}  // namespace BECore::Tests
