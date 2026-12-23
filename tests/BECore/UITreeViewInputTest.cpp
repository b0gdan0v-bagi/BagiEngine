#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/UIInput.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/UI/UITreeView.h>
#include <BECore/UI/UIVars.h>
#include <Common/Printers.h>
#include <Common/UIInputEvents.h>
#include <Common/UITestSupport.h>
#include <SDL3/SDL_keyboard.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        // A tree at (10, 10) with rows of 32 units: an action of the row itself and a button at its right
        constexpr const char* kTreeInputXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Hud"><components>
      <component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize">
        <elements>
          <element type="UITreeView" name="Assets" bind="assets" selectAction="Pick" multiSelect="true" x="10" y="10" width="300" height="160" indent="24">
            <children>
              <element type="UIElement" height="32" selectedColor="80,110,180,255">
                <components><component type="UIInputClicker" action="Open" value="$index"/></components>
                <children>
                  <element type="UIElement" x="200" width="48" height="32"><components><component type="UIInputClicker" action="Delete" value="$index"/></components></element>
                </children>
              </element>
            </children>
          </element>
        </elements>
      </component>
    </components></node>
  </nodes></scene>
</scenes></SceneManager>)";

        constexpr float kRow = 32.0f;
        constexpr float kTreeLeft = 10.0f;
        constexpr float kTreeTop = 10.0f;
        constexpr float kGutterX = kTreeLeft + 12.0f;    // in the gutter of a child of the root
        constexpr float kContentX = kTreeLeft + 100.0f;  // past the indent of the first levels
        constexpr float kButtonX = kTreeLeft + 250.0f;   // on the button of a child of the root
        constexpr uint32_t kGroups = 20;
        constexpr uint32_t kLeaves = 2;

        /// `g0` ... `g19` with the leaves `g<i>.0` and `g<i>.1`; keeps a selection and writes down what it was asked
        class ChoiceSource : public UITreeSource {
        public:
            String log;
            Vector<PoolString> chosen;

            [[nodiscard]] uint32_t GetChildCount(PoolString node) const override {
                if (node.Empty()) {
                    return kGroups;
                }
                return HasChildren(node) ? kLeaves : 0;
            }
            [[nodiscard]] PoolString GetChild(PoolString node, uint32_t index) const override {
                const String key = node.Empty() ? Format("g{}", index) : Format("{}.{}", node.ToStringView(), index);
                return PoolString::Intern(StringView(key));
            }
            [[nodiscard]] bool HasChildren(PoolString node) const override {
                return node.ToStringView().find('.') == StringView::npos;
            }
            [[nodiscard]] PoolString GetParent(PoolString node) const override {
                const StringView key = node.ToStringView();
                const size_t dot = key.rfind('.');
                return dot == StringView::npos ? PoolString{} : PoolString::Intern(key.substr(0, dot));
            }
            [[nodiscard]] uint64_t GetVersion() const override {
                return 0;
            }
            void BindItem(PoolString /*node*/, UIElement& /*row*/) override {}

            [[nodiscard]] bool IsSelected(PoolString node) const override {
                return std::find(chosen.begin(), chosen.end(), node) != chosen.end();
            }
            void Select(PoolString node, UITreeSelect how) override {
                if (how == UITreeSelect::Only) {
                    chosen.clear();
                }
                if (how == UITreeSelect::Remove) {
                    chosen.erase(std::remove(chosen.begin(), chosen.end(), node), chosen.end());
                } else if (!IsSelected(node)) {
                    chosen.push_back(node);
                }
                const char* const names[] = {"only", "add", "remove"};
                log += Format("{}{} {}", log.empty() ? "" : ", ", names[static_cast<size_t>(how)], node.ToStringView());
            }
        };

    }  // namespace

    class UITreeViewInputTest : public UISceneFixture {
    protected:
        void SetUp() override {
            UISceneFixture::SetUp();
            ASSERT_NO_FATAL_FAILURE(LoadScene(kTreeInputXml));
            UseCanvas("Hud"_intern);
        }

        void TearDown() override {
            SDL_SetModState(SDL_KMOD_NONE);
            UISceneFixture::TearDown();
        }

        /// The tree with a source of its own, drawn
        UITreeView& WithSource() {
            UITreeView& tree = Get<UITreeView>("Assets");
            _source = New<ChoiceSource>();
            Draw();  // the first layout gives the tree its rect
            tree.SetTreeSource(_source);
            Draw();
            return tree;
        }

        static float RowY(size_t row) {
            return kTreeTop + static_cast<float>(row) * kRow + kRow * 0.5f;
        }

        void Click(float x, size_t row, uint8_t clicks = 1, SDL_Keymod mod = SDL_KMOD_NONE) {
            SDL_SetModState(mod);
            SDL_MouseButtonEvent event = Button(x, RowY(row), true);
            event.clicks = clicks;
            CoreManager::GetUIInput().DispatchMouseButtonDown(event);
            event = Button(x, RowY(row), false);
            event.clicks = clicks;
            CoreManager::GetUIInput().DispatchMouseButtonUp(event);
            SDL_SetModState(SDL_KMOD_NONE);
            Draw();
        }

        /// The shown rows that are marked, by their place
        static String Marked(const UITreeView& tree) {
            String marked;
            const Span<const IntrusivePtr<UIElement>> shown = tree.GetShownChildren();
            for (size_t i = 0; i < shown.size(); ++i) {
                if (shown[i]->selected) {
                    marked += Format("{}{}", marked.empty() ? "" : " ", i);
                }
            }
            return marked;
        }

        IntrusivePtr<ChoiceSource> _source;
        ActionLog _actions;
    };

    TEST_F(UITreeViewInputTest, AClickInTheGutterTogglesAndChoosesNothing) {
        UITreeView& tree = WithSource();

        Click(kGutterX, 0);
        EXPECT_TRUE(tree.IsExpanded("g0"_intern));
        EXPECT_EQ(_actions.Total(), 0u) << "neither the tree nor the row's own clicker";
        EXPECT_TRUE(_source->log.empty());

        Click(kGutterX, 1);  // the triangle of a leaf is no triangle
        EXPECT_EQ(_actions.Values("Pick"), "g0.0");
        EXPECT_EQ(_actions.Values("Open"), "g0.0");

        Click(kGutterX, 0);
        EXPECT_FALSE(tree.IsExpanded("g0"_intern));
    }

    TEST_F(UITreeViewInputTest, PlainToggleAndRangeClicksAskTheSourceAndEmitOnce) {
        UITreeView& tree = WithSource();

        Click(kContentX, 1);
        EXPECT_EQ(_source->log, "only g1");
        EXPECT_EQ(_actions.Values("Pick"), "g1");
        EXPECT_EQ(Marked(tree), "1");

        _actions.Clear();
        _source->log.clear();
        Click(kContentX, 3, 1, SDL_KMOD_LCTRL);
        Click(kContentX, 3, 1, SDL_KMOD_LGUI);
        EXPECT_EQ(_source->log, "add g3, remove g3");
        EXPECT_EQ(_actions.Values("Pick"), "+g3 -g3");
        EXPECT_EQ(Marked(tree), "1");

        _actions.Clear();
        _source->log.clear();
        Click(kContentX, 1, 1, SDL_KMOD_LSHIFT);
        EXPECT_EQ(_source->log, "only g3, add g2, add g1") << "from the last click that was no range";
        EXPECT_EQ(_actions.Values("Pick"), "+g1");
        EXPECT_EQ(Marked(tree), "1 2 3");

        _source->log.clear();
        Click(kContentX, 4, 1, SDL_KMOD_LSHIFT);
        EXPECT_EQ(_source->log, "only g3, add g4") << "a range does not move where the next one starts";
    }

    TEST_F(UITreeViewInputTest, WithoutMultiSelectTheModifiersAreIgnored) {
        UITreeView& tree = WithSource();
        tree.multiSelect = false;

        Click(kContentX, 1);
        Click(kContentX, 2, 1, SDL_KMOD_LCTRL);
        Click(kContentX, 3, 1, SDL_KMOD_LSHIFT);
        EXPECT_EQ(_source->log, "only g1, only g2, only g3");
        EXPECT_EQ(_actions.Values("Pick"), "g1 g2 g3");
    }

    TEST_F(UITreeViewInputTest, TheVariableOfTheChoiceMarksTheRowsAndARangeFromVariablesNamesTheClickedNode) {
        UIVars& variables = CoreManager::GetUIVars();
        variables.Set("assets"_intern, 5);
        variables.Set("sel"_intern, StringView(" 3  1 nothing"));
        UITreeView& tree = Get<UITreeView>("Assets");
        tree.selectionBind = "sel"_intern;
        Draw();
        Draw();
        EXPECT_EQ(Marked(tree), "1 3");

        variables.Set("sel"_intern, StringView("0"));
        Draw();
        EXPECT_EQ(Marked(tree), "0");

        Click(kContentX, 2, 1, SDL_KMOD_LSHIFT);  // nowhere to start from: a plain click
        Click(kContentX, 4, 1, SDL_KMOD_LSHIFT);
        Click(kContentX, 0, 1, SDL_KMOD_LCTRL);
        EXPECT_EQ(_actions.Values("Pick"), "2 +4 -0") << "a toggle reads the variable";
        EXPECT_EQ(Marked(tree), "0") << "the app sets the variable, not the tree";
    }

    TEST_F(UITreeViewInputTest, AButtonInARowTakesItsOwnClick) {
        WithSource();
        Click(kButtonX, 1);
        EXPECT_EQ(_actions.Values("Delete"), "g1");
        EXPECT_EQ(_actions.Total(), 1u);
        EXPECT_TRUE(_source->log.empty());
    }

    TEST_F(UITreeViewInputTest, ADragScrollsAndChoosesNothing) {
        UITreeView& tree = WithSource();
        UIInput& input = CoreManager::GetUIInput();

        input.DispatchMouseButtonDown(Button(kContentX, RowY(3), true));
        input.DispatchMouseMotion(Motion(kContentX, RowY(2), SDL_BUTTON_LMASK));
        input.DispatchMouseMotion(Motion(kContentX, RowY(1), SDL_BUTTON_LMASK));
        input.DispatchMouseButtonUp(Button(kContentX, RowY(1), false));
        Draw();

        EXPECT_GT(tree.GetOffset(), 0.0f);
        EXPECT_EQ(_actions.Total(), 0u);
        EXPECT_TRUE(_source->log.empty());
    }

    TEST_F(UITreeViewInputTest, ADoubleClickTogglesANodeWithChildren) {
        UITreeView& tree = WithSource();

        Click(kContentX, 0, 1);
        Click(kContentX, 0, 2);
        EXPECT_TRUE(tree.IsExpanded("g0"_intern));
        EXPECT_EQ(_source->log, "only g0") << "the second click of the two chooses nothing again";
        EXPECT_EQ(_actions.Values("Open"), "g0 g0") << "the row's own clicker takes every click";

        _source->log.clear();
        Click(kContentX, 1, 1);
        Click(kContentX, 1, 2);
        EXPECT_EQ(_source->log, "only g0.0, only g0.0") << "a leaf is only chosen";

        _source->log.clear();
        Click(kContentX, 3, 2);  // the first click of this double one fell on another node
        EXPECT_FALSE(tree.IsExpanded("g1"_intern));
        EXPECT_EQ(_source->log, "only g1");
    }

    TEST_F(UITreeViewInputTest, ADisabledTreeDoesNothing) {
        UITreeView& tree = WithSource();
        tree.groupDisabled = true;

        Click(kContentX, 1);
        Click(kGutterX, 0);
        tree.Select("g2"_intern, UITreeChoice::Only);

        EXPECT_FALSE(tree.IsExpanded("g0"_intern));
        EXPECT_TRUE(_source->log.empty());
        EXPECT_EQ(_actions.Total(), 0u);
    }

}  // namespace BECore::Tests
