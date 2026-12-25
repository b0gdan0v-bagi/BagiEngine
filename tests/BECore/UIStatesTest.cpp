#include <BECore/GameManager/CoreManager.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Reflection/XmlSerializer.h>
#include <BECore/UI/UICanvasLayout.h>
#include <BECore/UI/UIDrawList.h>
#include <BECore/UI/UIInputClicker.h>
#include <BECore/UI/UIStatesComponent.h>
#include <BECore/UI/UIThemes.h>
#include <BECore/UI/UITransitionComponent.h>
#include <BECore/UI/UIVars.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <Common/UICanvasRoundTrip.h>
#include <Common/UITestSupport.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        UIVariantCondition Condition(const char* when) {
            const auto condition = UIVariantCondition::FromText(when);
            EXPECT_TRUE(condition.has_value()) << when;
            return condition.value_or(UIVariantCondition{});
        }

        /// A variant that sets the width of @p element
        UIVariant Widen(const char* when, const char* element, float width) {
            UIElementOverride override;
            override.element = PoolString::Intern(element);
            override.width = UILength::Px(width);
            UIVariant variant;
            variant.when = Condition(when);
            variant.overrides.push_back(override);
            return variant;
        }

        UIVariant Show(const char* when, const char* element, bool visible) {
            UIElementOverride override;
            override.element = PoolString::Intern(element);
            override.visible = visible;
            UIVariant variant;
            variant.when = Condition(when);
            variant.overrides.push_back(override);
            return variant;
        }

        constexpr Color kBlue{0, 0, 200, 255};
        constexpr Color kRed{200, 0, 0, 255};
        constexpr Color kGreen{0, 200, 0, 255};

        UIVariant Repaint(const char* when, const char* element, const UIPaintOverride& paint) {
            UIElementOverride override;
            override.element = PoolString::Intern(element);
            override.paint = paint;
            UIVariant variant;
            variant.when = Condition(when);
            variant.overrides.push_back(override);
            return variant;
        }

        // Two cards with a title each, so a state of one card can be told from a state of the other
        class UIStatesTest : public ::testing::Test {
        protected:
            void SetUp() override {
                _card = AddCard("Card"_intern, _title);
                _other = AddCard("Other"_intern, _otherTitle);
                _context.outputWidth = 1280.0f;
                _context.outputHeight = 720.0f;
            }

            void TearDown() override {
                CoreManager::GetUIVars().Clear();
            }

            UIElement* AddCard(PoolString name, UIElement*& title) {
                auto card = _layout.root->AddChild(name);
                auto child = card->AddChild("Title"_intern);
                child->style.rect.width = UILength::Px(10.0f);
                title = child.Get();
                return card.Get();
            }

            /// The colour of the one rect the screen draws after the next Update(): the title's fill, the only box with a colour
            Color DrawnColor() {
                _layout.Update(_context);
                _drawList.Rebuild(*_layout.root);
                _renderer->calls.clear();
                _drawList.Draw(*_renderer, 0.0, _themes);
                EXPECT_EQ(_renderer->calls.size(), 1u);
                return _renderer->calls.empty() ? Color{} : _renderer->calls.front().color;
            }

            /// The width the title has in the layout that the next Update() leaves
            float TitleWidth() {
                _layout.Update(_context);
                return _title->rect.w;
            }

            UICanvasLayout _layout;
            UILayoutContext _context;
            UIElement* _card = nullptr;
            UIElement* _title = nullptr;
            UIElement* _other = nullptr;
            UIElement* _otherTitle = nullptr;
            UIDrawList _drawList;
            UIThemes _themes;
            IntrusivePtr<RecordingRenderer> _renderer = BECore::New<RecordingRenderer>();
        };

    }  // namespace

    TEST(UIStatesConditionTest, StatePartsRoundTripAndKeepTheirCase) {
        const UIVariantCondition condition = Condition(" State : Hinted ; orientation:portrait; state:low ");

        ASSERT_EQ(condition.states.size(), 2u);
        EXPECT_EQ(condition.states[0], "Hinted"_intern);
        EXPECT_EQ(condition.ToText(), "orientation:portrait;state:Hinted;state:low");
        EXPECT_EQ(Condition(condition.ToText().c_str()), condition);
    }

    TEST(UIStatesConditionTest, AStateWithoutANameAndTooManyStatesAreErrors) {
        EXPECT_FALSE(UIVariantCondition::FromText("state:").has_value());
        EXPECT_FALSE(UIVariantCondition::FromText("state: ;orientation:portrait").has_value());

        String text;
        for (size_t i = 0; i < UIVariantCondition::kMaxStates; ++i) {
            text += "state:on;";
        }
        EXPECT_TRUE(UIVariantCondition::FromText(StringView(text)).has_value());
        text += "state:on";
        EXPECT_FALSE(UIVariantCondition::FromText(StringView(text)).has_value());
    }

    TEST_F(UIStatesTest, AStateOfAnAncestorHoldsForTheNamedDescendantAndNotForItsCousin) {
        _layout.variants.push_back(Widen("state:hinted", "Title", 40.0f));
        ASSERT_FLOAT_EQ(TitleWidth(), 10.0f);

        _card->SetState("hinted"_intern, true);

        EXPECT_FLOAT_EQ(TitleWidth(), 40.0f);
        EXPECT_FLOAT_EQ(_otherTitle->rect.w, 10.0f);

        _card->SetState("hinted"_intern, false);
        EXPECT_FLOAT_EQ(TitleWidth(), 10.0f);
    }

    TEST_F(UIStatesTest, AllStatesAndTheSizeMustHoldAndALaterVariantWins) {
        _layout.variants.push_back(Widen("state:hinted", "Title", 20.0f));
        _layout.variants.push_back(Widen("state:hinted;state:low;orientation:landscape", "Title", 30.0f));
        _layout.variants.push_back(Widen("state:low", "Title", 40.0f));

        _title->SetState("hinted"_intern, true);
        EXPECT_FLOAT_EQ(TitleWidth(), 20.0f);

        // The third one is later than the two-state one
        _card->SetState("low"_intern, true);
        EXPECT_FLOAT_EQ(TitleWidth(), 40.0f);

        _layout.variants.pop_back();
        _layout.Invalidate();
        EXPECT_FLOAT_EQ(TitleWidth(), 30.0f);

        _context.outputWidth = 720.0f;
        _context.outputHeight = 1280.0f;
        EXPECT_FLOAT_EQ(TitleWidth(), 20.0f);
    }

    TEST_F(UIStatesTest, AVisibleOverrideShowsAndHidesAndTheLeaveRuns) {
        _title->style.visible = false;
        _title->AddComponent<UITransitionComponent>().duration = 1.0f;
        _layout.variants.push_back(Show("state:hinted", "Title", true));
        _layout.Update(_context);
        ASSERT_FALSE(_title->active.visible);

        _card->SetState("hinted"_intern, true);
        _layout.time = 1.0;
        _layout.Update(_context);
        EXPECT_TRUE(_title->active.visible);

        _layout.time = 3.0;
        _layout.AdvanceTransitions(_layout.time);
        _layout.Update(_context);
        _card->SetState("hinted"_intern, false);
        _layout.Update(_context);
        EXPECT_TRUE(_title->active.visible) << "on its way out";
        EXPECT_TRUE(_layout.IsTransitioning(3.5));

        _layout.time = 4.5;
        EXPECT_TRUE(_layout.AdvanceTransitions(_layout.time));
        _layout.Update(_context);
        EXPECT_FALSE(_title->active.visible);
    }

    TEST_F(UIStatesTest, RecycleTurnsTheStatesOff) {
        _layout.variants.push_back(Widen("state:hinted", "Title", 40.0f));
        _title->SetState("hinted"_intern, true);
        ASSERT_FLOAT_EQ(TitleWidth(), 40.0f);

        _title->Recycle();

        EXPECT_FALSE(_title->IsStateOn("hinted"_intern));
        EXPECT_FLOAT_EQ(TitleWidth(), 10.0f);
    }

    TEST_F(UIStatesTest, VariantsAreChosenAgainOnlyWhenAStateTheyNameChanges) {
        _layout.variants.push_back(Widen("state:hinted", "Title", 40.0f));
        _layout.Update(_context);
        const uint32_t runs = _layout.GetVariantRuns();

        CoreManager::GetUIVars().Set("score"_intern, 1);
        _card->SetState("unnamed"_intern, true);
        _layout.Update(_context);
        EXPECT_EQ(_layout.GetVariantRuns(), runs);

        _card->SetState("hinted"_intern, true);
        _layout.Update(_context);
        _layout.Update(_context);
        EXPECT_EQ(_layout.GetVariantRuns(), runs + 1);
    }

    TEST_F(UIStatesTest, SourcesNameAStateVariantOnlyForAnElementThatHasTheState) {
        const Vector<UIVariant> variants = {Widen("state:hinted", "Title", 40.0f)};
        Vector<IntrusivePtr<UIElement>> path;
        ASSERT_TRUE(_layout.root->FindPathTo(*_title, path));
        const Rect bounds{0.0f, 0.0f, 1280.0f, 720.0f};
        Vector<UIVariantSource> sources;
        _card->SetState("hinted"_intern, true);

        UIVariants::Sources(variants, bounds, "Title"_intern, sources, path);
        EXPECT_EQ(sources.size(), 1u);

        path.clear();
        ASSERT_TRUE(_layout.root->FindPathTo(*_otherTitle, path));
        UIVariants::Sources(variants, bounds, "Title"_intern, sources, path);
        EXPECT_TRUE(sources.empty());
    }

    TEST_F(UIStatesTest, AScreenThatDoesNotFitOnlyWithAStateOnIsReportedUnderItsName) {
        _title->style.rect.height = UILength::Px(10.0f);
        _layout.variants = {Widen("state:wide", "Title", 5000.0f), Widen("state:low", "Title", 20.0f)};
        _layout.Update(_context);
        const UILayoutValidatorOptions options;

        const Vector<UILayoutIssue> issues = _layout.ValidateStates(options);

        ASSERT_FALSE(issues.empty());
        for (const UILayoutIssue& issue : issues) {
            EXPECT_EQ(issue.state, "wide"_intern);
            EXPECT_EQ(issue.element, "Title"_intern);
        }
        EXPECT_TRUE(_layout.Validate(options).empty());  // the live layout is as it was
        EXPECT_FALSE(_layout.root->IsStateOn("wide"_intern));
        EXPECT_FLOAT_EQ(TitleWidth(), 10.0f);
    }

    TEST_F(UIStatesTest, ACanvasWithNoStateIsValidatedWithNoLayoutOfItsOwn) {
        _layout.variants = {Widen("orientation:landscape", "Title", 20.0f)};
        _layout.Update(_context);
        const uint32_t layouts = _layout.GetLayoutRuns();

        EXPECT_TRUE(_layout.ValidateStates({}).empty());
        EXPECT_EQ(_layout.GetLayoutRuns(), layouts);
    }

    TEST(UIStatesConditionTest, EveryLookAttributeOfAnOverrideSurvivesTheFileRoundTrip) {
        UIElementOverride all;
        all.element = "Card"_intern;
        all.paint.color = UIColor(kRed);
        all.paint.hoverColor = UIColor(1, 2, 3, 4);
        all.paint.pressedColor = UIColor(5, 6, 7, 8);
        all.paint.disabledColor = UIColor(9, 10, 11, 12);
        all.paint.selectedColor = UIColor(13, 14, 15, 16);
        all.paint.gradientColor = UIColor(17, 18, 19, 20);
        all.paint.borderColor = UIColor::FromToken("accent"_intern);
        all.paint.borderWidth = 0.0f;  // an explicit "no border" is the author's choice
        all.paint.highlight = UIColor(21, 22, 23, 24);
        all.paint.shadow = UIPaintShadow{{1.0f, 2.0f, 3.0f, 4.0f, kGreen}, {}};
        all.paint.glow = UIPaintShadow{{0.0f, 0.0f, 6.0f, 0.0f, Color{0, 0, 0, 0}}, "accent"_intern};
        all.paint.opacity = 0.5f;
        all.paint.textColor = UIColor(25, 26, 27, 28);
        all.paint.tint = UIColor(29, 30, 31, 32);
        UIVariant variant;
        variant.when = Condition("state:hinted");
        variant.overrides.push_back(all);

        XmlSerializer serializer;
        ASSERT_TRUE(serializer.BeginObject("variant"));
        variant.Serialize(serializer);
        serializer.EndObject();
        const String xml = serializer.SaveToString();
        XmlDeserializer deserializer;
        ASSERT_TRUE(deserializer.LoadFromString(StringView(xml)));
        UIVariant loaded;
        ASSERT_TRUE(deserializer.BeginObject("variant"));
        loaded.Deserialize(deserializer);
        deserializer.EndObject();

        EXPECT_FALSE(deserializer.HasErrors());
        EXPECT_TRUE(loaded == variant) << xml.c_str();
    }

    TEST_F(UIStatesTest, AStateLookIsDrawnWhileTheStateIsOnAndTheAuthoredOneStaysInTheElement) {
        _title->style.rect.height = UILength::Px(10.0f);
        _title->color = kBlue;
        UIPaintOverride paint;
        paint.color = UIColor(kRed);
        paint.opacity = 0.5f;
        _layout.variants.push_back(Repaint("state:hinted", "Title", paint));
        ASSERT_TRUE(ColorsEqual(DrawnColor(), kBlue));

        _card->SetState("hinted"_intern, true);
        const Color hinted = DrawnColor();
        EXPECT_EQ(hinted.r, kRed.r);
        EXPECT_NEAR(hinted.a, 127, 1);
        EXPECT_TRUE(ColorsEqual(_title->color, kBlue));
        EXPECT_FLOAT_EQ(_title->opacity, 1.0f);

        _card->SetState("hinted"_intern, false);
        EXPECT_TRUE(ColorsEqual(DrawnColor(), kBlue));
    }

    TEST_F(UIStatesTest, ATokenOfAStateLookFollowsTheTheme) {
        _themes.Set("day"_intern, "accent", kRed);
        _themes.Set("night"_intern, "accent", kGreen);
        _themes.SetDefaultTheme("day"_intern);
        _title->style.rect.height = UILength::Px(10.0f);
        _title->color = kBlue;
        UIPaintOverride paint;
        paint.color = UIColor::FromToken("accent"_intern);
        _layout.variants.push_back(Repaint("state:hinted", "Title", paint));
        ASSERT_TRUE(ColorsEqual(DrawnColor(), kBlue));  // resolved once already, before the token arrives

        _title->SetState("hinted"_intern, true);
        EXPECT_TRUE(ColorsEqual(DrawnColor(), kRed));

        ASSERT_TRUE(_themes.SetTheme("night"_intern));
        EXPECT_TRUE(ColorsEqual(DrawnColor(), kGreen));
    }

    // Named states change the base; the hover look is derived over it, and an authored hover colour stays until a state replaces it too
    TEST_F(UIStatesTest, TheHoverLookIsTakenOverTheStateColour) {
        _title->color = kBlue;
        _title->AddComponent<UIInputClicker>();
        UIPaintOverride red;
        red.color = UIColor(kRed);
        UIPaintOverride greenHover;
        greenHover.hoverColor = UIColor(kGreen);
        _layout.variants.push_back(Repaint("state:hinted", "Title", red));
        _layout.variants.push_back(Repaint("state:low", "Title", greenHover));
        _title->SetState("hinted"_intern, true);
        _layout.Update(_context);
        _title->hovered = true;
        EXPECT_TRUE(ColorsEqual(_title->GetStateLook().fill, ShiftColor(kRed, kHoverBrighten)));

        _title->hoverColor = kBlue;
        EXPECT_TRUE(ColorsEqual(_title->GetStateLook().fill, kBlue));

        _title->SetState("low"_intern, true);
        _layout.Update(_context);
        EXPECT_TRUE(ColorsEqual(_title->GetStateLook().fill, kGreen));
    }

    TEST_F(UIStatesTest, ABoundVariableSwitchesTheStateWithNoInvalidate) {
        _card->AddComponent<UIStatesComponent>().bind = "hinted:puzzle.hinted; low : timer.low";
        _layout.variants.push_back(Widen("state:hinted", "Title", 40.0f));
        ASSERT_FLOAT_EQ(TitleWidth(), 10.0f);

        CoreManager::GetUIVars().Set("puzzle.hinted"_intern, true);
        EXPECT_FLOAT_EQ(TitleWidth(), 40.0f);
        EXPECT_FLOAT_EQ(_otherTitle->rect.w, 10.0f);

        CoreManager::GetUIVars().Set("puzzle.hinted"_intern, "1");  // only `true` is on
        EXPECT_FLOAT_EQ(TitleWidth(), 10.0f);
    }

    TEST_F(UIStatesTest, AStateIsOnWhileCodeOrItsVariableHoldsIt) {
        _card->AddComponent<UIStatesComponent>().bind = "hinted:puzzle.hinted";
        _layout.variants.push_back(Widen("state:hinted", "Title", 40.0f));
        CoreManager::GetUIVars().Set("puzzle.hinted"_intern, true);
        _card->SetState("hinted"_intern, true);
        ASSERT_FLOAT_EQ(TitleWidth(), 40.0f);

        _card->SetState("hinted"_intern, false);
        EXPECT_FLOAT_EQ(TitleWidth(), 40.0f) << "the variable still holds it";

        _card->SetState("hinted"_intern, true);
        CoreManager::GetUIVars().Set("puzzle.hinted"_intern, false);
        EXPECT_FLOAT_EQ(TitleWidth(), 40.0f) << "code still holds it";

        _card->SetState("hinted"_intern, false);
        EXPECT_FLOAT_EQ(TitleWidth(), 10.0f);
    }

    TEST_F(UIStatesTest, ABadPartOfABindingIsOneWarningAndTheOthersWork) {
        LogRecorder log;
        _card->AddComponent<UIStatesComponent>().bind = "broken;hinted:puzzle.hinted;";
        _layout.variants.push_back(Widen("state:hinted", "Title", 40.0f));
        CoreManager::GetUIVars().Set("puzzle.hinted"_intern, true);

        EXPECT_FLOAT_EQ(TitleWidth(), 40.0f);
        CoreManager::GetUIVars().Set("unrelated"_intern, 1);
        _layout.Update(_context);
        LogEvent::Flush();

        EXPECT_EQ(log.Count(LogLevel::Warning, {"'broken'"}), 1u);
    }

    namespace {

        constexpr const char* kStatesSceneXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Hud" layer="10"><components>
      <component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize">
        <elements>
          <element type="UIElement" name="Card" x="10" y="10" width="300" height="100">
            <components><component type="UIStatesComponent" bind="hinted:puzzle.hinted"/></components>
          </element>
        </elements>
      </component>
    </components></node>
  </nodes></scene>
</scenes></SceneManager>)";

    }  // namespace

    class UIStatesSceneTest : public UISceneFixture {};

    TEST_F(UIStatesSceneTest, ACanvasAndASceneSwitchAStateByTheElementName) {
        ASSERT_NO_FATAL_FAILURE(LoadScene(kStatesSceneXml));
        Scene& scene = Require(_manager->GetSceneByName("Main"_intern));

        EXPECT_TRUE(_canvas->SetElementState("Card"_intern, "warning"_intern, true));
        EXPECT_TRUE(El("Card").IsStateOn("warning"_intern));
        EXPECT_TRUE(UICanvasComponent::SetElementStateByName(scene, "Card"_intern, "warning"_intern, false));
        EXPECT_FALSE(El("Card").IsStateOn("warning"_intern));

        EXPECT_FALSE(_canvas->SetElementState("Nothing"_intern, "warning"_intern, true));
        EXPECT_FALSE(UICanvasComponent::SetElementStateByName(scene, "Nothing"_intern, "warning"_intern, true));
    }

    TEST_F(UIStatesSceneTest, TheBindingSurvivesASaveAndALoad) {
        ASSERT_NO_FATAL_FAILURE(LoadScene(kStatesSceneXml));
        const IntrusivePtr<UICanvasComponent> loaded = XmlRoundTrip(*_canvas);
        ASSERT_TRUE(loaded);
        UIElement& card = Require(loaded->GetRoot().FindByName("Card"_intern));

        CoreManager::GetUIVars().Set("puzzle.hinted"_intern, true);

        EXPECT_TRUE(card.IsStateOn("hinted"_intern));
    }

}  // namespace BECore::Tests
