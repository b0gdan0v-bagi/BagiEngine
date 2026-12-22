#include <BECore/Time/Time.h>
#include <BECore/UI/UIBadgeComponent.h>
#include <BECore/UI/UICounterComponent.h>
#include <BECore/UI/UIImageComponent.h>
#include <BECore/UI/UIListView.h>
#include <BECore/UI/UIProgressBar.h>
#include <Common/FreshText.h>
#include <Common/Printers.h>
#include <Common/RecordingRenderer.h>
#include <Common/UIInputEvents.h>
#include <Common/UITestSupport.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr float kPitch = 100.0f;

        // "Heroes" at (0, 0, 200 x 300) over items of 200 x 100, every field of which names its item by a token
        constexpr const char* kSceneXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Hud" layer="10"><components>
      <component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize">
        <elements>
          <element type="UIListView" name="Heroes" bind="heroes" x="0" y="0" width="200" height="300">
            <children>
              <element type="UIElement" name="Item" height="100" color="40,40,40,255">
                <components>
                  <component type="UIInputClicker" action="Pick" value="$index"/>
                  <component type="UITooltipComponent" text="{.hint}"/>
                  <component type="UIBadgeComponent" bind=".news" kind="Count"/>
                </components>
                <children>
                  <element type="UIElement" name="Title" x="0" y="0" width="140" height="30">
                    <components><component type="UITextComponent" text="{.name} ({$index}) {{.x}}" wrap="false"/></components>
                  </element>
                  <element type="UIProgressBar" name="Health" bind=".health" maxValue="100" x="0" y="30" width="100" height="10"/>
                  <element type="UIElement" name="Icon" x="150" y="0" width="30" height="30">
                    <components><component type="UIImageComponent" sprite="{.icon}"/></components>
                  </element>
                  <element type="UIElement" name="Gold" x="100" y="40" width="60" height="20">
                    <components><component type="UITextComponent" text="-"/><component type="UICounterComponent" bind=".gold" duration="0"/></components>
                  </element>
                  <element type="UIElement" name="Switch" x="0" y="60" width="100" height="40">
                    <components><component type="UIInputClicker"/><component type="UIToggleComponent" bind=".on" action="Flip-$index"/></components>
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

        class TitleSource : public UIListSource {
        public:
            [[nodiscard]] uint32_t GetCount() const override {
                return 2;
            }
            [[nodiscard]] uint64_t GetVersion() const override {
                return 0;
            }
            void BindItem(uint32_t index, UIElement& item) override {
                if (index == 1) {
                    item.children.front()->GetComponent<UITextComponent>()->text = "from code";
                }
            }
        };

        void Set(StringView name, StringView value) {
            CoreManager::GetUIVars().Set(PoolString::Intern(name), value);
        }

    }  // namespace

    class UIListDataTest : public UISceneFixture {
    protected:
        void SetUp() override {
            UISceneFixture::SetUp();
            CoreManager::GetTime().Reset();
            ASSERT_NO_FATAL_FAILURE(LoadScene(kSceneXml));
            ASSERT_TRUE(_canvas);
            Draw();
        }

        void TearDown() override {
            UISceneFixture::TearDown();
            CoreManager::GetTime().Reset();
        }

        UIListView& List() const {
            return Get<UIListView>("Heroes");
        }

        size_t Shown() const {
            return List().GetShownChildren().size();
        }

        /// The element named @p name in the shown item @p k, the item itself for an empty name
        UIElement& In(size_t k, const char* name = "") const {
            UIElement& item = *List().GetShownChildren()[k];
            UIElement* found = *name == '\0' ? &item : item.FindByName(PoolString::Intern(name));
            if (found == nullptr) {
                [&] { FAIL() << name << " is not in an item"; }();
                return item;
            }
            return *found;
        }

        String Title(size_t k) const {
            return ShownText(In(k, "Title"));
        }

        PoolString Sprite(size_t k) const {
            return In(k, "Icon").GetComponent<UIImageComponent>()->sprite;
        }

        String Gold(size_t k) const {
            UIElement& element = In(k, "Gold");
            const String* shown = element.GetComponent<UICounterComponent>()->GetTextOverride(element);
            return shown ? *shown : String();
        }

        float Health(size_t k) const {
            return static_cast<const UIProgressBar&>(In(k, "Health")).GetFraction();
        }

        uint32_t News(size_t k) const {
            return In(k).GetComponent<UIBadgeComponent>()->GetCount();
        }

        String Tooltip(size_t k) const {
            return CoreManager::GetUIVars().Expand(StringView(In(k).GetTooltipText()));
        }

        /// Shows the item @p index first
        void Show(uint32_t index) {
            List().ScrollToItem(index);
            Draw();
        }

        static void Click(float x, float y) {
            CoreManager::GetUIInput().DispatchMouseButtonDown(Button(x, y, true));
            CoreManager::GetUIInput().DispatchMouseButtonUp(Button(x, y, false));
        }
    };

    TEST_F(UIListDataTest, TheCountIsTheVariableOfBind) {
        EXPECT_EQ(Shown(), 0u) << "nobody set it";

        Set("heroes", "2");
        Draw();
        EXPECT_EQ(List().GetItemCount(), 2u);
        EXPECT_EQ(Shown(), 2u);

        for (const char* none : {"2.5", "-4", "0", "many", "inf", ""}) {
            Set("heroes", "3");
            Draw();
            Set("heroes", none);
            Draw();
            EXPECT_EQ(List().GetItemCount(), 0u) << "'" << none << "'";
            EXPECT_EQ(Shown(), 0u) << "'" << none << "'";
        }

        Set("heroes", "1e12");
        Draw();
        EXPECT_EQ(List().GetItemCount(), UIListView::kMaxItemCount);
    }

    TEST_F(UIListDataTest, AnItemShowsItsOwnVariablesAlsoOnesSetAfterTheBind) {
        Set("heroes", "1000");
        Set("heroes.0.name", "Ann");
        Set("heroes.0.health", "25");
        Set("heroes.0.gold", "7");
        Set("heroes.0.news", "1");
        Set("heroes.0.news.mail", "2");
        Set("heroes.500.name", "Zed");
        Set("heroes.500.icon", "zed");
        Draw();

        EXPECT_EQ(Title(0), "Ann (0) {.x}");
        EXPECT_EQ(Title(1), " (1) {.x}");
        EXPECT_FLOAT_EQ(Health(0), 0.25f);
        EXPECT_EQ(Gold(0), "7");
        EXPECT_EQ(News(0), 3u);
        EXPECT_EQ(News(1), 0u);
        EXPECT_TRUE(Sprite(0).Empty());

        Set("heroes.0.icon", "ann");
        Set("heroes.0.hint", "the first one");
        Set("heroes.1.name", "Bob");
        Set("heroes.1.health", "50");
        Set("heroes.1.gold", "9");
        Draw();
        EXPECT_EQ(Sprite(0), "ann"_intern);
        EXPECT_EQ(Tooltip(0), "the first one");
        EXPECT_EQ(Title(1), "Bob (1) {.x}");
        EXPECT_FLOAT_EQ(Health(1), 0.5f);
        EXPECT_EQ(Gold(1), "9");

        Show(500);
        EXPECT_EQ(Title(0), "Zed (500) {.x}");
        EXPECT_EQ(Sprite(0), "zed"_intern);
        EXPECT_EQ(Tooltip(0), "");
        EXPECT_FLOAT_EQ(Health(0), 0.0f);
        EXPECT_EQ(Gold(0), "");
        EXPECT_EQ(News(0), 0u);
    }

    TEST_F(UIListDataTest, AClickSaysWhichItem) {
        Set("heroes", "1000");
        Set("heroes.500.on", "true");
        Draw();
        const ActionLog actions;

        Click(130.0f, 90.0f);
        Click(50.0f, 80.0f);
        Show(500);
        Click(130.0f, 90.0f);  // the right edge is the scroll bar's after a scroll
        Click(50.0f, 80.0f);

        ASSERT_EQ(actions.Total(), 4u);
        const auto expect = [&](size_t i, StringView action, StringView value) {
            EXPECT_EQ(actions.All()[i].action.ToStringView(), action);
            EXPECT_EQ(actions.All()[i].value.ToStringView(), value);
        };
        expect(0, "Pick", "0");
        expect(1, "Flip-0", "true");
        expect(2, "Pick", "500");
        expect(3, "Flip-500", "false");
    }

    TEST_F(UIListDataTest, TheNamesOfEveryItemAreInternedWithTheCountAndAScrollAddsNone) {
        const String bind = FreshText("crowd");
        List().bind = PoolString::Intern(StringView(bind));
        _canvas->Invalidate();
        Set(StringView(bind), "200");
        Draw();
        ASSERT_GT(Shown(), 0u);

        const size_t interned = PoolString::GetStats().misses;
        for (uint32_t index = 0; index < 200; index += 7) {
            Show(index);
        }
        EXPECT_EQ(PoolString::GetStats().misses, interned);
    }

    TEST_F(UIListDataTest, WithASourceBindStillNamesTheItemsAndWhatTheSourceWritesStands) {
        Set("heroes", "50");
        Set("heroes.0.name", "Ann");
        Set("heroes.1.name", "Bob");
        List().SetSource(New<TitleSource>());
        Draw();

        ASSERT_EQ(Shown(), 2u) << "the source counts, not the variable";
        EXPECT_EQ(Title(0), "Ann (0) {.x}");
        EXPECT_EQ(Title(1), "from code");

        Set("heroes.0.icon", "ann");
        Draw();
        EXPECT_EQ(Sprite(0), "ann"_intern);
    }

}  // namespace BECore::Tests
