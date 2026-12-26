#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/UIInput.h>
#include <BECore/Time/Time.h>
#include <BECore/UI/UIBadgeComponent.h>
#include <BECore/UI/UICounterComponent.h>
#include <BECore/UI/UIDropdown.h>
#include <BECore/UI/UIListView.h>
#include <BECore/UI/UISliderComponent.h>
#include <BECore/UI/UITextFieldComponent.h>
#include <BECore/UI/UIVars.h>
#include <Common/RecordingRenderer.h>
#include <Common/UIInputEvents.h>
#include <Common/UITestSupport.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr double kFrame = 1.0 / 64.0;  // a binary fraction, so the game clock adds it up exactly
        constexpr int kFrameLimit = 1000;
        constexpr uint32_t kCount = 1000;
        constexpr float kPitch = 100.0f;
        constexpr float kViewHeight = 300.0f;
        constexpr float kMaxOffset = static_cast<float>(kCount) * kPitch - kViewHeight;

        // "List" at (0, 0, 200 x 300) over items of 200 x 100. An item: a clickable plate with hover, then in its upper half a slider, a field and a dropdown, and below them a horizontal view and a
        // counter
        constexpr const char* kSceneXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Hud" layer="10"><components>
      <component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize">
        <elements>
          <element type="UIListView" name="List" x="0" y="0" width="200" height="300">
            <children>
              <element type="UIElement" name="Item" height="100" color="40,40,40,255">
                <components><component type="UIInputClicker" action="Pick"/></components>
                <children>
                  <element type="UIElement" name="Volume" x="0" y="0" width="60" height="50">
                    <components><component type="UISliderComponent" bind="listVolume" action="SetVolume"/></components>
                  </element>
                  <element type="UIElement" name="Name" x="60" y="0" width="60" height="50" color="30,30,30,255">
                    <components><component type="UITextFieldComponent"/></components>
                  </element>
                  <element type="UIDropdown" name="Mode" x="120" y="0" width="60" height="30" optionHeight="20" color="90,90,90,255">
                    <children>
                      <element type="UIElement" name="Option" color="70,70,100,255"><components><component type="UIInputClicker" value="one"/></components></element>
                    </children>
                  </element>
                  <element type="UIScrollView" name="Side" x="0" y="60" width="100" height="30" scrollAxis="Horizontal">
                    <children><element type="UIElement" name="Wide" x="0" y="0" width="400" height="30" color="60,60,60,255"/></children>
                  </element>
                  <element type="UIElement" name="Gold" x="100" y="60" width="40" height="30">
                    <components><component type="UITextComponent" text="0"/><component type="UICounterComponent" bind="listGold" duration="60"/></components>
                  </element>
                </children>
              </element>
            </children>
          </element>
        </elements>
      </component>
    </components></node>
  </nodes></scene>
</scenes></SceneManager>)";

        /// Which index each element shows, and how often one was bound
        class IndexSource : public UIListSource {
        public:
            uint32_t count = kCount;
            uint64_t version = 0;
            uint32_t binds = 0;
            HashMap<const UIElement*, uint32_t> bound;

            [[nodiscard]] uint32_t GetCount() const override {
                return count;
            }
            [[nodiscard]] uint64_t GetVersion() const override {
                return version;
            }
            void BindItem(uint32_t index, UIElement& item) override {
                ++binds;
                bound[&item] = index;
            }
        };

    }  // namespace

    class UIListViewInputTest : public UISceneFixture {
    protected:
        void SetUp() override {
            UISceneFixture::SetUp();
            CoreManager::GetTime().Reset();
            ASSERT_NO_FATAL_FAILURE(LoadScene(kSceneXml));
            ASSERT_TRUE(_canvas);
            _source = New<IndexSource>();
            List().SetSource(_source);
            Frame();
        }

        void TearDown() override {
            UISceneFixture::TearDown();
            CoreManager::GetTime().Reset();
        }

        UIListView& List() const {
            return Get<UIListView>("List");
        }

        void Frame() {
            CoreManager::GetTime().Advance(kFrame);
            Draw();
        }

        /// Frames until the list stops moving
        void Settle() {
            for (int frame = 0; frame < kFrameLimit && List().GetMotion().IsMoving(); ++frame) {
                Frame();
            }
            Frame();
        }

        UIElement& Item(size_t k) const {
            return *List().GetShownChildren()[k];
        }

        /// The element named @p name in the shown item @p k
        UIElement& In(size_t k, const char* name) const {
            UIElement* found = Item(k).FindByName(PoolString::Intern(name));
            if (found == nullptr) {
                [&] { FAIL() << name << " is not in an item"; }();
                return Item(k);
            }
            return *found;
        }

        Vector<const UIElement*> ShownSet() const {
            Vector<const UIElement*> shown;
            for (const auto& item : List().GetShownChildren()) {
                shown.push_back(item.Get());
            }
            eastl::sort(shown.begin(), shown.end());
            return shown;
        }

        /// Every shown element was bound to the index of its place and stands there
        void ExpectEachAtItsIndex() const {
            const UIListView& list = List();
            const auto shown = list.GetShownChildren();
            ASSERT_GT(shown.size(), 0u);
            for (size_t k = 0; k < shown.size(); ++k) {
                const uint32_t index = list.GetFirstShown() + static_cast<uint32_t>(k);
                EXPECT_EQ(_source->bound[shown[k].Get()], index) << "item " << k;
                EXPECT_NEAR(shown[k]->rect.y, static_cast<float>(index) * kPitch - list.GetOffset(), 0.1f) << "item " << k;
            }
        }

        static UIInput& Input() {
            return CoreManager::GetUIInput();
        }

        static void Press(float x, float y) {
            Input().DispatchMouseButtonDown(Button(x, y, true));
        }

        static void Release(float x, float y) {
            Input().DispatchMouseButtonUp(Button(x, y, false));
        }

        static void Click(float x, float y) {
            Press(x, y);
            Release(x, y);
        }

        static void Hover(float x, float y, SDL_MouseButtonFlags held = 0) {
            Input().DispatchMouseMotion(Motion(x, y, held));
        }

        IntrusivePtr<IndexSource> _source;
    };

    TEST_F(UIListViewInputTest, AScrollMovesIndexesThroughTheSameElements) {
        const Vector<const UIElement*> elements = ShownSet();
        const auto expectSame = [&] {
            EXPECT_EQ(ShownSet(), elements);
            ExpectEachAtItsIndex();
        };

        List().ScrollTo(12345.0f);
        Frame();
        EXPECT_EQ(List().GetFirstShown(), 123u);
        expectSame();

        const uint32_t before = _source->binds;
        List().ScrollTo(12445.0f);
        EXPECT_EQ(_source->binds, before + 1) << "one row came in";
        expectSame();

        Input().DispatchMouseWheel(WheelTurn(100.0f, 200.0f, 0.0f, -3.0f));
        Settle();
        EXPECT_GT(List().GetOffset(), 12445.0f);
        expectSame();

        Press(100.0f, 250.0f);
        Hover(100.0f, 50.0f, SDL_BUTTON_LMASK);
        Frame();
        expectSame();
        Release(100.0f, 50.0f);
        Settle();
        expectSame();

        List().ScrollToItem(kCount - 1, false);
        Frame();
        EXPECT_FLOAT_EQ(List().GetOffset(), kMaxOffset);
        EXPECT_EQ(List().GetFirstShown() + List().GetShownChildren().size(), kCount);
        expectSame();
    }

    // A badge sticks out of its item, so an item drawn after the one below it covers that one's badge
    TEST_F(UIListViewInputTest, AScrollKeepsTheDrawOrderOfTheItems) {
        constexpr Color kPlate{40, 40, 40, 255};
        constexpr Color kBadge{220, 50, 50, 255};  // the default of UIBadgeComponent
        constexpr float kTolerance = 1.0f;         // the soft edge of a dot
        List().children.front()->AddComponent<UIBadgeComponent>().bind = "listBadge"_intern;
        CoreManager::GetUIVars().Set("listBadge"_intern, 1);
        _canvas->Invalidate();
        const auto is = [](const Color& color, const Color& other) { return color.r == other.r && color.g == other.g && color.b == other.b; };

        // By one row and by several, both ways, then past the whole pool
        for (const float offset : {0.0f, 100.0f, 300.0f, 200.0f, 0.0f, 5000.0f, 5100.0f}) {
            SCOPED_TRACE(offset);
            List().ScrollTo(offset);
            Frame();

            Vector<float> drawn;  // the top of each item plate and the middle of each badge, which is at its item's top
            for (const DrawCall& call : _renderer->calls) {
                if (is(call.color, kPlate)) {
                    drawn.push_back(call.rect.y);
                } else if (is(call.color, kBadge)) {
                    drawn.push_back(call.rect.y + call.rect.h * 0.5f);
                }
            }
            const size_t shown = List().GetShownChildren().size();
            ASSERT_EQ(drawn.size(), 2 * shown);
            const float top = static_cast<float>(List().GetFirstShown()) * kPitch - List().GetOffset();
            for (size_t i = 0; i < drawn.size(); ++i) {
                const size_t item = i / 2;  // each plate, then its badge, then the item below
                EXPECT_NEAR(drawn[i], top + static_cast<float>(item) * kPitch, kTolerance) << "draw " << i;
            }
        }
    }

    TEST_F(UIListViewInputTest, ADragPastAnEndKeepsTheItemsOfThatEnd) {
        Press(100.0f, 100.0f);
        Hover(100.0f, 260.0f, SDL_BUTTON_LMASK);
        Frame();
        ASSERT_LT(List().GetOffset(), 0.0f);
        EXPECT_EQ(List().GetFirstShown(), 0u);
        ExpectEachAtItsIndex();
        Release(100.0f, 260.0f);
        Settle();

        List().ScrollTo(kMaxOffset);
        Press(100.0f, 260.0f);
        Hover(100.0f, 40.0f, SDL_BUTTON_LMASK);
        Frame();
        ASSERT_GT(List().GetOffset(), kMaxOffset);
        EXPECT_EQ(List().GetFirstShown() + List().GetShownChildren().size(), kCount);
        ExpectEachAtItsIndex();
        Release(100.0f, 40.0f);
        Settle();
        EXPECT_FLOAT_EQ(List().GetOffset(), kMaxOffset);
        ExpectEachAtItsIndex();
    }

    TEST_F(UIListViewInputTest, ASnappedReleaseEndsOnARow) {
        List().snap = UIScrollSnap::Start;
        _canvas->Invalidate();
        Frame();
        Press(100.0f, 290.0f);
        Hover(100.0f, 140.0f, SDL_BUTTON_LMASK);
        Frame();
        Release(100.0f, 140.0f);
        Settle();

        EXPECT_GT(List().GetOffset(), 0.0f);
        EXPECT_NEAR(std::remainder(List().GetOffset(), kPitch), 0.0f, 0.1f);
        ExpectEachAtItsIndex();
    }

    TEST_F(UIListViewInputTest, ACountThatChangesIsShownWithNoInvalidate) {
        List().ScrollTo(kMaxOffset);
        Frame();

        _source->count = 2;
        Frame();
        Settle();
        EXPECT_EQ(List().GetShownChildren().size(), 2u);
        EXPECT_FLOAT_EQ(List().GetOffset(), 0.0f);
        ExpectEachAtItsIndex();

        _source->count = 0;
        Frame();
        EXPECT_EQ(List().GetShownChildren().size(), 0u);

        _source->count = kCount;
        Frame();
        ExpectEachAtItsIndex();

        auto other = New<IndexSource>();
        other->count = 1;
        List().SetSource(other);
        Frame();
        ASSERT_EQ(List().GetShownChildren().size(), 1u);
        EXPECT_EQ(other->bound.count(&Item(0)), 1u);
    }

    TEST_F(UIListViewInputTest, ACountThatShrankIsNeverBoundPastItsEndByAScroll) {
        _source->count = 5;
        List().ScrollTo(4000.0f);  // before the canvas looked at the source again
        for (const auto& [element, index] : _source->bound) {
            EXPECT_LT(index, 5u) << "a scroll bound an index the source does not have any more";
        }
        Frame();
        Settle();
        EXPECT_EQ(List().GetFirstShown() + List().GetShownChildren().size(), 5u);
        ExpectEachAtItsIndex();
    }

    TEST_F(UIListViewInputTest, ARefreshKeepsWhatWasDoneWithAnItemAndARecycleDropsIt) {
        Click(90.0f, 25.0f);  // the field of the first item
        Frame();
        auto& field = *In(0, "Name").GetComponent<UITextFieldComponent>();
        ASSERT_TRUE(Input().GetTextInput().DispatchText("abc"));
        In(0, "Side").AsScrollView()->ScrollTo(50.0f);
        CoreManager::GetUIVars().Set("listGold"_intern, "0");
        Frame();
        CoreManager::GetUIVars().Set("listGold"_intern, "100");
        Hover(150.0f, 80.0f);
        Frame();
        const auto& gold = *In(0, "Gold").GetComponent<UICounterComponent>();
        ASSERT_TRUE(gold.IsRolling());
        UIElement& item = Item(0);
        ASSERT_TRUE(item.hovered);

        const uint32_t binds = _source->binds;
        ++_source->version;
        Frame();
        EXPECT_EQ(_source->binds, binds + static_cast<uint32_t>(List().GetShownChildren().size()));
        EXPECT_TRUE(item.hovered);
        EXPECT_TRUE(gold.IsRolling());
        EXPECT_TRUE(field.IsEdited());
        EXPECT_EQ(field.GetValue(), "abc");
        EXPECT_FLOAT_EQ(In(0, "Side").AsScrollView()->GetOffset(), 50.0f);

        List().ScrollTo(500.0f);
        Frame();
        ASSERT_EQ(_source->bound[&item], 5u) << "the element of the first item shows another one";
        EXPECT_FALSE(item.hovered);
        EXPECT_FALSE(gold.IsRolling()) << "the number of another item is not reached from this one's";
        EXPECT_FALSE(field.IsEdited());
        EXPECT_EQ(field.GetValue(), "");
        EXPECT_FALSE(Input().GetTextInput().HasFocus());
        EXPECT_FLOAT_EQ(item.FindByName("Side"_intern)->AsScrollView()->GetOffset(), 0.0f);
    }

    TEST_F(UIListViewInputTest, AnOpenDropdownOfARecycledItemCloses) {
        Click(150.0f, 15.0f);
        Frame();
        UIElement& dropdown = In(0, "Mode");
        ASSERT_TRUE(dropdown.IsPopupOpen());

        List().ScrollTo(500.0f);
        Frame();
        EXPECT_FALSE(dropdown.IsPopupOpen());
        Frame();
        const UIElement& option = *dropdown.children.front();
        EXPECT_TRUE(option.rect.IsEmpty());
    }

    TEST_F(UIListViewInputTest, APressOnAnItemThatIsScrolledAwayClicksNothing) {
        const ActionLog actions;
        Click(150.0f, 80.0f);
        ASSERT_EQ(actions.Count("Pick"), 1u);

        Press(150.0f, 80.0f);
        UIElement& pressed = Item(0);
        ASSERT_TRUE(pressed.pressed);
        List().ScrollTo(500.0f);
        Frame();
        EXPECT_FALSE(pressed.pressed);
        Release(150.0f, 80.0f);
        EXPECT_EQ(actions.Count("Pick"), 1u);
    }

    TEST_F(UIListViewInputTest, ASliderHeldWhileItsItemIsScrolledAwayIsLetGo) {
        const ActionLog actions;
        Press(10.0f, 25.0f);
        Hover(30.0f, 25.0f, SDL_BUTTON_LMASK);
        const size_t whileHeld = actions.Count("SetVolume");
        ASSERT_GT(whileHeld, 0u);

        List().ScrollTo(500.0f);
        Frame();
        Hover(50.0f, 25.0f, SDL_BUTTON_LMASK);
        EXPECT_EQ(actions.Count("SetVolume"), whileHeld);
        Release(50.0f, 25.0f);
    }

}  // namespace BECore::Tests
