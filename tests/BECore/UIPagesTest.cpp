#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/UIInput.h>
#include <BECore/UI/UICanvasLayout.h>
#include <BECore/UI/UIDropdown.h>
#include <BECore/UI/UIPages.h>
#include <BECore/UI/UITextFieldComponent.h>
#include <BECore/UI/UITransitionComponent.h>
#include <BECore/UI/UIVars.h>
#include <Common/Printers.h>
#include <Common/UICanvasRoundTrip.h>
#include <Common/UIInputEvents.h>
#include <Common/UITestSupport.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        // Pages (0, 0, 400 x 300) on a Screen canvas in window pixels. `heroes` holds a part that a variant hides, a text field and a dropdown; `shop` holds a button too small to
        // touch and pages of its own; `off` is authored hidden
        constexpr const char* kPagesXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Hud" layer="10"><components>
      <component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize">
        <elements>
          <element type="UIPages" name="Pages" bind="tab" width="400" height="300">
            <children>
              <element type="UIElement" name="heroes" anchor="Stretch" color="200,0,0,255" blocksInput="true">
                <children>
                  <element type="UIElement" name="Extra" x="300" y="10" width="50" height="50" color="0,0,200,255"/>
                  <element type="UIElement" name="HeroName" x="10" y="80" width="216" height="48" fontSize="20">
                    <components><component type="UIInputClicker"/><component type="UITextFieldComponent" bind="heroName"/></components>
                  </element>
                  <element type="UIDropdown" name="Pick" bind="pick" x="10" y="140" width="200" height="48">
                    <children>
                      <element type="UIElement" name="PickA" height="48"><components><component type="UIInputClicker" value="a"/></components></element>
                    </children>
                  </element>
                </children>
              </element>
              <element type="UIElement" name="shop" anchor="Stretch" color="0,200,0,255" blocksInput="true">
                <children>
                  <element type="UIElement" name="Tiny" x="10" y="10" width="10" height="10"><components><component type="UIInputClicker"/></components></element>
                  <element type="UIPages" name="ShopPages" bind="shopTab" x="0" y="100" width="200" height="100">
                    <children>
                      <element type="UIElement" name="coins" anchor="Stretch"/>
                      <element type="UIElement" name="gems" anchor="Stretch"/>
                    </children>
                  </element>
                </children>
              </element>
              <element type="UIElement" name="off" anchor="Stretch" visible="false" blocksInput="true"/>
            </children>
          </element>
        </elements>
        <variants><variant when="orientation:landscape"><overrides><set element="Extra" visible="false"/></overrides></variant></variants>
      </component>
    </components></node>
  </nodes></scene>
</scenes></SceneManager>)";

    }  // namespace

    class UIPagesTest : public UISceneFixture {
    protected:
        void SetUp() override {
            UISceneFixture::SetUp();
            ASSERT_NO_FATAL_FAILURE(LoadScene(kPagesXml));
            ASSERT_TRUE(_canvas);
        }

        void Show(StringView page) {
            CoreManager::GetUIVars().Set("tab"_intern, page);
            Draw();
        }

        bool Shown(const char* name) const {
            return !El(name).rect.IsEmpty();
        }

        UIElement* Hit(float x, float y) const {
            return _canvas->GetLayout().HitTest(x, y);
        }
    };

    // Drawn, hit and laid out are one thing for a page: the other pages are hidden, and the next draw follows the variable with no Invalidate()
    TEST_F(UIPagesTest, OnlyTheShownPageIsLaidOutDrawnAndHit) {
        const Color shopFill{0, 200, 0, 255};
        const auto drawsShop = [&] { return std::any_of(_renderer->calls.begin(), _renderer->calls.end(), [&](const DrawCall& call) { return ColorsEqual(call.color, shopFill); }); };
        Show("heroes");
        EXPECT_TRUE(Shown("heroes"));
        EXPECT_FALSE(Shown("shop"));
        EXPECT_FALSE(Shown("Tiny"));
        EXPECT_FALSE(drawsShop());
        EXPECT_EQ(Hit(350.0f, 250.0f), &El("heroes"));

        Show("shop");
        EXPECT_FALSE(Shown("heroes"));
        EXPECT_FALSE(Shown("HeroName"));
        EXPECT_TRUE(Shown("shop"));
        EXPECT_TRUE(drawsShop());
        EXPECT_EQ(Hit(350.0f, 250.0f), &El("shop"));
    }

    TEST_F(UIPagesTest, AVariableThatNamesNoPageShowsTheFirstVisibleChild) {
        Draw();
        EXPECT_TRUE(Shown("heroes")) << "unset";
        Show("shop");
        Show("nothing of the kind");
        EXPECT_TRUE(Shown("heroes")) << "unknown value";
        EXPECT_FALSE(Shown("shop"));

        ASSERT_TRUE(_canvas->SetElementVisible("heroes"_intern, false));
        Draw();
        EXPECT_FALSE(Shown("heroes"));
        EXPECT_TRUE(Shown("shop")) << "the fallback passes over a hidden child";
    }

    TEST_F(UIPagesTest, AHiddenPageStaysHiddenWhenTheVariableNamesIt) {
        Show("off");
        EXPECT_FALSE(Shown("off"));
        EXPECT_FALSE(Shown("heroes"));
        EXPECT_FALSE(Shown("shop"));
    }

    // A page that comes back gets its variants again, not the `active` it was left with
    TEST_F(UIPagesTest, WhatAVariantHidesOnAPageStaysHiddenAndTheRestComesBack) {
        Show("heroes");
        for (int round = 0; round < 2; ++round) {
            Show("shop");
            Show("heroes");
            EXPECT_FALSE(Shown("Extra")) << round;
            EXPECT_TRUE(Shown("HeroName")) << round;
        }
    }

    TEST_F(UIPagesTest, OnlyAChangeThatMovesAPageLaysTheCanvasOutAgain) {
        Show("shop");
        const uint32_t runs = _canvas->GetLayout().GetLayoutRuns();

        CoreManager::GetUIVars().Set("unrelated"_intern, 1);
        Draw();
        CoreManager::GetUIVars().Set("tab"_intern, "shop");  // the same value: no change at all
        Draw();
        EXPECT_EQ(_canvas->GetLayout().GetLayoutRuns(), runs);

        CoreManager::GetUIVars().Set("tab"_intern, "heroes");
        Draw();
        EXPECT_EQ(_canvas->GetLayout().GetLayoutRuns(), runs + 1);
    }

    TEST_F(UIPagesTest, PagesInsideAPageFollowTheirOwnVariable) {
        CoreManager::GetUIVars().Set("shopTab"_intern, "gems");
        Show("heroes");
        EXPECT_FALSE(Shown("gems")) << "the outer page is hidden";

        Show("shop");
        EXPECT_TRUE(Shown("gems"));
        EXPECT_FALSE(Shown("coins"));

        CoreManager::GetUIVars().Set("shopTab"_intern, "coins");
        Draw();
        EXPECT_TRUE(Shown("coins"));
        EXPECT_FALSE(Shown("gems"));
    }

    TEST_F(UIPagesTest, APopupAndATextFocusOnAPageThatLeavesAreDropped) {
        Show("heroes");
        UIElement& field = El("HeroName");
        const float x = field.rect.x + 5.0f;
        const float y = field.rect.y + field.rect.h * 0.5f;
        CoreManager::GetUIInput().DispatchMouseButtonDown(Button(x, y, true));
        CoreManager::GetUIInput().DispatchMouseButtonUp(Button(x, y, false));
        ASSERT_TRUE(ComponentOf<UITextFieldComponent>("HeroName").IsEdited());
        UIDropdown& dropdown = Get<UIDropdown>("Pick");
        dropdown.Open();
        Draw();
        ASSERT_TRUE(dropdown.IsPopupOpen());

        Show("shop");
        Draw();  // a popup that went with its page is closed by the look at the popups of the next draw
        EXPECT_FALSE(dropdown.IsPopupOpen());
        EXPECT_FALSE(ComponentOf<UITextFieldComponent>("HeroName").IsEdited());
        EXPECT_EQ(Hit(20.0f, 195.0f), &El("shop")) << "no option of the closed list is left there";
    }

    // The validator judges what a person can see: a screen test sets the variable for each tab
    TEST_F(UIPagesTest, TheValidatorSeesTheShownPageOnly) {
        const auto reportsTiny = [&] {
            for (const UILayoutIssue& issue : _canvas->GetLayout().Validate({})) {
                if (issue.kind == UILayoutIssueKind::TouchTargetTooSmall && issue.element == "Tiny"_intern) {
                    return true;
                }
            }
            return false;
        };
        Show("heroes");
        EXPECT_FALSE(reportsTiny());
        Show("shop");
        EXPECT_TRUE(reportsTiny());
    }

    TEST_F(UIPagesTest, ASaveKeepsWhatWasAuthoredNotThePageThatIsShown) {
        const Vector<IntrusivePtr<UIElement>>& elements = _canvas->_elements;
        ASSERT_EQ(elements.size(), 1u);
        const String authored = ElementToXml(*elements[0]);

        Show("shop");

        const auto loaded = XmlRoundTrip(*_canvas);
        ASSERT_TRUE(loaded);
        ASSERT_EQ(loaded->_elements.size(), 1u);
        EXPECT_STREQ(ElementToXml(*loaded->_elements[0]).c_str(), authored.c_str());
    }

    // Pure: the layout with its own clock. A page is an element, so its transition component fades it out while the next one fades in
    TEST_F(UIPagesTest, APageWithATransitionLeavesAndArrivesOverItsDuration) {
        UICanvasLayout layout;
        auto pages = New<UIPages>();
        pages->bind = "tab"_intern;
        for (const PoolString name : {PoolString("first"_intern), PoolString("second"_intern)}) {
            const auto page = pages->AddChild(name);
            page->AddComponent<UITransitionComponent>().duration = 1.0f;
        }
        layout.root->children.push_back(pages);
        UIElement& first = *pages->children[0];
        UIElement& second = *pages->children[1];
        UILayoutContext context;
        context.outputWidth = 400.0f;
        context.outputHeight = 300.0f;
        layout.Update(context);
        ASSERT_TRUE(first.active.visible);
        ASSERT_FALSE(second.active.visible);

        CoreManager::GetUIVars().Set("tab"_intern, "second");
        layout.time = 1.0;
        layout.Update(context);
        EXPECT_TRUE(first.active.visible) << "on its way out";
        EXPECT_TRUE(first.inputLocked);
        EXPECT_TRUE(second.active.visible);
        EXPECT_TRUE(layout.IsTransitioning(1.5));

        layout.time = 2.5;
        EXPECT_TRUE(layout.AdvanceTransitions(2.5));
        layout.Update(context);
        EXPECT_FALSE(first.active.visible);
        EXPECT_TRUE(second.active.visible);
        EXPECT_FALSE(second.inputLocked);
    }

}  // namespace BECore::Tests
