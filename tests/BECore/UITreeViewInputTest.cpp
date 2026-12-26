#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/UIInput.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/UI/UIInputClicker.h>
#include <BECore/UI/UITextFieldComponent.h>
#include <BECore/UI/UITreeView.h>
#include <BECore/UI/UIVars.h>
#include <BECore/Utils/FunctionRef.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <Common/Printers.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <Common/UIInputEvents.h>
#include <Common/UITestSupport.h>
#include <SDL3/SDL_keyboard.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        // A tree at (10, 10) with rows of 32 units: an action of the row itself, a button at its right and a hidden rename field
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
                  <element type="UIElement" name="Field" x="48" width="140" height="32" visible="false" color="30,30,40,255">
                    <components><component type="UIInputClicker"/><component type="UITextFieldComponent" bind="assetName"/></components>
                  </element>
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

        constexpr const char* kPlainRowXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Hud"><components>
      <component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize">
        <elements>
          <element type="UITreeView" name="Assets" bind="assets" selectionBind="sel" x="10" y="10" width="300" height="160">
            <children>
              <element type="UIElement" height="32" selectedColor="80,110,180,255" stateDuration="0">
                <children>
                  <element type="UIElement" width="140" height="32">
                    <components><component type="UITextComponent" text="Row" textColor="200,100,50,255" selectedTextColor="10,20,30,255" wrap="false"/></components>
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

        const Color kChosenFill{80, 110, 180, 255};
        const Color kCaption{200, 100, 50, 255};
        const Color kChosenCaption{10, 20, 30, 255};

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
            String renamed;  ///< `<node>=<name>` of every rename
            bool renameable = false;
            uint32_t inserted = 0;  ///< nodes ahead of `g0`
            uint64_t version = 0;

            [[nodiscard]] uint32_t GetChildCount(PoolString node) const override {
                if (node.Empty()) {
                    return kGroups + inserted;
                }
                return HasChildren(node) ? kLeaves : 0;
            }
            [[nodiscard]] PoolString GetChild(PoolString node, uint32_t index) const override {
                String key;
                if (!node.Empty()) {
                    key = Format("{}.{}", node.ToStringView(), index);
                } else {
                    key = index < inserted ? Format("new{}", index) : Format("g{}", index - inserted);
                }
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
                return version;
            }
            [[nodiscard]] bool CanRename(PoolString /*node*/) const override {
                return renameable;
            }
            [[nodiscard]] StringView GetName(PoolString node) const override {
                return node.ToStringView();
            }
            void Rename(PoolString node, StringView name) override {
                renamed += Format("{}={}", node.ToStringView(), name);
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

        /// Runs a function on every action, as a game's handler would
        class OnAnyAction : public SubscriptionHolder {
        public:
            explicit OnAnyAction(MoveOnlyFunction<void()> run) : _run(std::move(run)) {
                Subscribe<InputEvents::ActionEvent, &OnAnyAction::OnAction>(this);
            }

        private:
            void OnAction(const InputEvents::ActionEvent& /*event*/) {
                _run();
            }

            MoveOnlyFunction<void()> _run;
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
            Text().Blur();
            UISceneFixture::TearDown();
        }

        static UITextInput& Text() {
            return CoreManager::GetUIInput().GetTextInput();
        }

        static StringView Var(const char* name) {
            return CoreManager::GetUIVars().Get(PoolString::Intern(name));
        }

        static void Key(SDL_Keycode key) {
            EXPECT_TRUE(Text().DispatchKeyDown(key, SDL_KMOD_NONE, false));
        }

        /// The tree with a source whose nodes can be renamed
        UITreeView& Renameable() {
            UITreeView& tree = WithSource();
            tree.renameAction = "Rename"_intern;
            _source->renameable = true;
            return tree;
        }

        /// The rename of @p node, begun and given the keyboard by a draw
        void Rename(UITreeView& tree, PoolString node) {
            ASSERT_TRUE(tree.BeginRename(node));
            Draw();
            ASSERT_TRUE(_canvas->GetTextFocus()) << node.ToStringView().data();
        }

        /// The shown rows whose rename field is on the screen, by their place
        static String Fields(const UITreeView& tree) {
            String fields;
            const Span<const IntrusivePtr<UIElement>> shown = tree.GetShownChildren();
            for (size_t i = 0; i < shown.size(); ++i) {
                if (!shown[i]->children.front()->rect.IsEmpty()) {
                    fields += Format("{}{}", fields.empty() ? "" : " ", i);
                }
            }
            return fields;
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

        /// Whether something of the last frame in the box of @p row is painted in the fill of a chosen row
        [[nodiscard]] bool IsFilledAsChosen(const UIElement& row) const {
            for (const DrawCall& call : _renderer->calls) {
                if (call.rect.y + call.rect.h * 0.5f < row.rect.y || call.rect.y + call.rect.h * 0.5f >= row.rect.y + row.rect.h) {
                    continue;
                }
                if (call.kind == DrawKind::Rect && ColorsEqual(call.color, kChosenFill)) {
                    return true;
                }
                const bool inMesh = std::any_of(call.vertices.begin(), call.vertices.end(), [](const GeometryVertex& vertex) { return ColorsEqual(vertex.color, kChosenFill); });
                if (inMesh) {
                    return true;
                }
            }
            return false;
        }

        /// The colour of the glyphs drawn in the box of @p row in the last frame; all zero when there are none
        [[nodiscard]] Color CaptionColor(const UIElement& row) const {
            for (const DrawCall& call : _renderer->calls) {
                if (call.kind == DrawKind::Texture && RectInside(call.rect, row.rect)) {
                    return call.color;
                }
            }
            return Color{};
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
        EXPECT_EQ(_actions.LastNode(), _canvas->GetNode().GetNodeId());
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

    TEST_F(UITreeViewInputTest, AChosenRowWithNoClickerIsDrawnInItsSelectedColor) {
        ASSERT_NO_FATAL_FAILURE(LoadScene(kPlainRowXml));
        UIVars& variables = CoreManager::GetUIVars();
        variables.Set("assets"_intern, 3);
        variables.Set("sel"_intern, StringView("1"));
        Draw();
        Draw();
        const UITreeView& tree = Get<UITreeView>("Assets");
        const Span<const IntrusivePtr<UIElement>> shown = tree.GetShownChildren();
        ASSERT_EQ(shown.size(), 3u);

        for (size_t i = 0; i < shown.size(); ++i) {
            EXPECT_EQ(IsFilledAsChosen(*shown[i]), i == 1) << i;
            EXPECT_PRED2(ColorsEqual, CaptionColor(*shown[i]), i == 1 ? kChosenCaption : kCaption) << i;
        }

        // `stateLook="false"` holds on a row too
        shown[1]->AddComponent<UIInputClicker>().stateLook = false;
        Draw();
        EXPECT_FALSE(IsFilledAsChosen(*shown[1]));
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

    TEST_F(UITreeViewInputTest, TheRowsOfADisabledTreeAreShownDisabled) {
        UITreeView& tree = WithSource();
        const auto disabledRows = [&tree] {
            const Span<const IntrusivePtr<UIElement>> shown = tree.GetShownChildren();
            return std::count_if(shown.begin(), shown.end(), [](const IntrusivePtr<UIElement>& row) { return row->GetVisualState().disabled; });
        };

        tree.groupDisabled = true;
        Draw();
        ASSERT_FALSE(tree.GetShownChildren().empty());
        EXPECT_EQ(disabledRows(), static_cast<ptrdiff_t>(tree.GetShownChildren().size()));

        tree.groupDisabled = false;
        Draw();
        EXPECT_EQ(disabledRows(), 0);
    }

    TEST_F(UITreeViewInputTest, ARenameShowsTheFieldOfOneRowAndEnterGivesTheNameToTheSource) {
        UITreeView& tree = Renameable();
        EXPECT_EQ(Fields(tree), "");

        ASSERT_NO_FATAL_FAILURE(Rename(tree, "g1"_intern));
        EXPECT_EQ(Fields(tree), "1");
        EXPECT_EQ(tree.GetRenaming(), "g1"_intern);
        const UIElement& field = *_canvas->GetTextFocus();
        EXPECT_EQ(&field, tree.GetShownChildren()[1]->children.front().Get());

        Click(kContentX, 1);  // on the field
        EXPECT_EQ(_canvas->GetTextFocus(), &field);
        EXPECT_EQ(_actions.Total(), 0u);
        ASSERT_NO_FATAL_FAILURE(Rename(tree, "g2"_intern));
        EXPECT_TRUE(Text().DispatchText("Hero"));
        Key(SDLK_RETURN);
        Draw();

        EXPECT_EQ(_source->renamed, "g2=Hero") << "the name was selected, so typing replaced it";
        EXPECT_EQ(_actions.Values("Rename"), "g2");
        EXPECT_EQ(_actions.Total(), 1u);
        EXPECT_EQ(_actions.LastNode(), _canvas->GetNode().GetNodeId());
        EXPECT_FALSE(Text().HasFocus());
        EXPECT_TRUE(tree.GetRenaming().Empty());
        EXPECT_EQ(Fields(tree), "");
    }

    TEST_F(UITreeViewInputTest, ADoubleClickRenamesANodeOfVariablesWithAnActionInsteadOfTogglingIt) {
        UIVars& variables = CoreManager::GetUIVars();
        variables.Set("assets"_intern, 3);
        variables.Set("assets.1"_intern, 1);
        variables.Set("assets.1.name"_intern, StringView("Art"));
        UITreeView& tree = Get<UITreeView>("Assets");
        Draw();
        Draw();
        EXPECT_FALSE(tree.BeginRename("1"_intern)) << "no action would tell the app";

        tree.renameAction = "Rename"_intern;
        Click(kContentX, 1, 1);
        Click(kContentX, 1, 2);
        ASSERT_TRUE(Text().HasFocus());
        EXPECT_FALSE(tree.IsExpanded("1"_intern));
        EXPECT_EQ(Var("assetName"), "Art");

        EXPECT_TRUE(Text().DispatchText("Sound"));
        _actions.Clear();
        Key(SDLK_RETURN);
        EXPECT_EQ(_actions.Values("Rename"), "1");
        EXPECT_EQ(Var("assetName"), "Sound");
    }

    TEST_F(UITreeViewInputTest, EveryOtherEndOfARenameCancelsItWithNoEvent) {
        UITreeView& tree = Renameable();
        tree.SetExpanded("g0"_intern, true);
        Draw();

        const auto cancels = [&](const char* how, PoolString node, FunctionRef<void()> lose) {
            tree.ScrollTo(0.0f);
            Draw();
            ASSERT_NO_FATAL_FAILURE(Rename(tree, node));
            UITextFieldComponent& field = Require(_canvas->GetTextFocus()->GetComponent<UITextFieldComponent>());
            lose();
            Text().Update();
            Draw();
            EXPECT_FALSE(Text().HasFocus()) << how;
            EXPECT_FALSE(field.IsEdited()) << how;
            EXPECT_TRUE(tree.GetRenaming().Empty()) << how;
            EXPECT_EQ(Fields(tree), "") << how;
            EXPECT_FALSE(Text().DispatchText("x")) << how;
        };

        cancels("Escape", "g0"_intern, [] { Key(SDLK_ESCAPE); });
        cancels("a press elsewhere", "g0"_intern, [&] { Click(kButtonX, 3); });
        _actions.Clear();
        cancels("scrolled far away", "g0"_intern, [&] { tree.ScrollTo(kRow * 10.0f); });
        cancels("scrolled just out of view", "g3"_intern, [&] { tree.ScrollTo(0.0f); });
        cancels("an ancestor collapsed", "g0.1"_intern, [&] { tree.SetExpanded("g0"_intern, false); });
        cancels("the node moved", "g1"_intern, [&] {
            _source->inserted = 1;
            ++_source->version;
        });
        cancels("an edit of the tree", "g1"_intern, [&] { _canvas->Invalidate(); });
        cancels("from code", "g1"_intern, [&] { tree.CancelRename(); });
        cancels("a disabled tree", "g1"_intern, [&] { tree.groupDisabled = true; });

        EXPECT_TRUE(_source->renamed.empty());
        EXPECT_EQ(_actions.Total(), 0u);
    }

    TEST_F(UITreeViewInputTest, ARenameBegunAgainBeforeTheNextDrawStays) {
        UITreeView& tree = Renameable();
        ASSERT_NO_FATAL_FAILURE(Rename(tree, "g1"_intern));
        tree.CancelRename();
        ASSERT_NO_FATAL_FAILURE(Rename(tree, "g1"_intern));
        EXPECT_EQ(tree.GetRenaming(), "g1"_intern);
        EXPECT_EQ(Fields(tree), "1");
    }

    TEST_F(UITreeViewInputTest, ACanvasDestroyedWhileRenamingLeavesNothingFocused) {
        UITreeView& tree = Renameable();
        ASSERT_NO_FATAL_FAILURE(Rename(tree, "g1"_intern));

        _canvas.Reset();
        _manager.Reset();

        EXPECT_FALSE(Text().HasFocus());
        EXPECT_FALSE(Text().DispatchText("x"));
    }

    TEST_F(UITreeViewInputTest, TheHandlerOfARenameMayDestroyTheScreen) {
        UITreeView& tree = Renameable();
        ASSERT_NO_FATAL_FAILURE(Rename(tree, "g1"_intern));
        OnAnyAction leave([this] {
            _canvas.Reset();
            _manager.Reset();
        });

        Key(SDLK_RETURN);

        EXPECT_EQ(_source->renamed, "g1=g1");
        EXPECT_FALSE(Text().HasFocus());
    }

}  // namespace BECore::Tests
