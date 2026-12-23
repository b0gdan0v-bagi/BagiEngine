#include <BECore/UI/UICanvasLayout.h>
#include <BECore/UI/UIImageComponent.h>
#include <BECore/UI/UITreeView.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <Common/UIScreenTestSupport.h>
#include <Common/UITestSupport.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr float kViewX = 10.0f;
        constexpr float kViewY = 20.0f;
        constexpr float kViewWidth = 200.0f;
        constexpr float kViewHeight = 300.0f;
        constexpr float kRow = 30.0f;
        constexpr float kIndent = UITreeView::kDefaultIndent;
        constexpr float kLabelWidth = 50.0f;
        constexpr size_t kWindow = 11;  // ceil(300 / 30) + 1
        constexpr uint32_t kGroups = 100;
        constexpr uint32_t kLeaves = 3;

        /// `g0` ... `g99` with the leaves `g<i>.0` ... `g<i>.2`, more levels of the same with a higher `levels`; a row's label says the node it was bound to
        class GroupSource : public UITreeSource {
        public:
            uint32_t groups = kGroups;
            uint32_t leaves = kLeaves;
            uint32_t levels = 2;
            uint64_t version = 0;

            [[nodiscard]] uint32_t GetChildCount(PoolString node) const override {
                if (node.Empty()) {
                    return groups;
                }
                return HasChildren(node) ? leaves : 0;
            }
            [[nodiscard]] PoolString GetChild(PoolString node, uint32_t index) const override {
                const String key = node.Empty() ? Format("g{}", index) : Format("{}.{}", node.ToStringView(), index);
                return PoolString::Intern(StringView(key));
            }
            [[nodiscard]] bool HasChildren(PoolString node) const override {
                const StringView key = node.ToStringView();
                return std::count(key.begin(), key.end(), '.') + 1 < levels;
            }
            [[nodiscard]] PoolString GetParent(PoolString node) const override {
                const StringView key = node.ToStringView();
                const size_t dot = key.rfind('.');
                return dot == StringView::npos ? PoolString{} : PoolString::Intern(key.substr(0, dot));
            }
            [[nodiscard]] uint64_t GetVersion() const override {
                return version;
            }
            void BindItem(PoolString node, UIElement& row) override {
                if (auto* text = row.children.front()->GetComponent<UITextComponent>()) {
                    text->text.assign(node.CStr());
                }
            }
        };

        UILayoutContext Output() {
            UILayoutContext context;
            context.outputWidth = 800.0f;
            context.outputHeight = 600.0f;
            return context;
        }

        /// A canvas at scale 1 with one tree in it, whose row template is a plate with a label at its left
        struct TreeScreen {
            UICanvasLayout canvas;
            IntrusivePtr<UITreeView> tree = New<UITreeView>();
            IntrusivePtr<UIElement> rowTemplate;
            IntrusivePtr<GroupSource> source = New<GroupSource>();

            TreeScreen() {
                canvas.params.scaleMode = CanvasScaleMode::ConstantPixelSize;
                tree->name = "Assets"_intern;
                tree->scrollBar = UIScrollBarMode::Never;
                tree->style.rect.x = UILength::Px(kViewX);
                tree->style.rect.y = UILength::Px(kViewY);
                tree->style.rect.width = UILength::Px(kViewWidth);
                tree->style.rect.height = UILength::Px(kViewHeight);
                canvas.root->children.push_back(tree);

                rowTemplate = tree->AddChild("Row"_intern);
                rowTemplate->style.rect.height = UILength::Px(kRow);
                auto label = rowTemplate->AddChild("Label"_intern);
                label->style.rect.width = UILength::Px(kLabelWidth);
                label->style.rect.height = UILength::Px(kRow);
                label->AddComponent<UITextComponent>();

                tree->SetTreeSource(source);
                canvas.Invalidate();
                canvas.Update(Output());
            }

            /// The next look of the canvas, with no `Invalidate()`; @return whether the layout ran
            bool Update() {
                return canvas.Update(Output());
            }
            [[nodiscard]] UIElement& Row(size_t k) const {
                return *tree->GetShownChildren()[k];
            }
            [[nodiscard]] size_t Shown() const {
                return tree->GetShownChildren().size();
            }
            /// The node the label of shown row @p k was bound to
            [[nodiscard]] String Label(size_t k) const {
                return Require(Row(k).children.front()->GetComponent<UITextComponent>()).text;
            }
            [[nodiscard]] UIElement* FindShown(StringView node) const {
                for (size_t k = 0; k < Shown(); ++k) {
                    if (StringView(Label(k)) == node) {
                        return &Row(k);
                    }
                }
                return nullptr;
            }
        };

        /// The box around what the overlay of the tree drew within the height of the row at @p y
        Rect DrawnIn(const RecordingRenderer& renderer, float y) {
            Rect box;
            float right = 0.0f;
            float bottom = 0.0f;
            bool any = false;
            for (const DrawCall& call : renderer.calls) {
                const Rect& part = call.rect;
                if (part.y < y || part.y >= y + kRow) {
                    continue;
                }
                box.x = any ? std::min(box.x, part.x) : part.x;
                box.y = any ? std::min(box.y, part.y) : part.y;
                right = any ? std::max(right, part.x + part.w) : part.x + part.w;
                bottom = any ? std::max(bottom, part.y + part.h) : part.y + part.h;
                any = true;
            }
            return any ? Rect{box.x, box.y, right - box.x, bottom - box.y} : Rect{};
        }

        constexpr const char* kVariableTreeXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Hud"><components>
      <component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize">
        <elements>
          <element type="UITreeView" name="Assets" bind="assets" x="10" y="10" width="300" height="300" indent="24">
            <children>
              <element type="UIElement" height="32" layout="Stack" direction="Horizontal">
                <components><component type="UIInputClicker" action="Open-$index" value="$index"/></components>
                <children>
                  <element type="UIElement" width="24" height="24"><components><component type="UIImageComponent" sprite="{.icon}"/></components></element>
                  <element type="UIElement" flex="1" height="100%"><components><component type="UITextComponent" text="{.name} {$index}" wrap="false"/></components></element>
                  <element type="UIElement" width="40" height="100%"><components><component type="UITextComponent" text="{.badge}"/></components></element>
                </children>
              </element>
            </children>
          </element>
        </elements>
      </component>
    </components></node>
  </nodes></scene>
</scenes></SceneManager>)";

    }  // namespace

    class UITreeViewTest : public UISceneFixture {};

    TEST_F(UITreeViewTest, OnlyTheRowsNearTheViewExistAndEveryLevelIsIndented) {
        TreeScreen screen;
        screen.tree->SetExpanded("g0"_intern, true);

        ASSERT_EQ(screen.tree->GetRows().size(), kGroups + kLeaves);
        ASSERT_EQ(screen.Shown(), kWindow);
        EXPECT_FLOAT_EQ(screen.tree->GetContentExtent(), static_cast<float>(kGroups + kLeaves) * kRow);
        EXPECT_STREQ(screen.Label(1).c_str(), "g0.0");
        for (size_t k = 0; k < 2; ++k) {
            const float y = kViewY + static_cast<float>(k) * kRow;
            ExpectRect(screen.Row(k).rect, kViewX, y, kViewWidth, kRow);  // the box spans the view
            ExpectRect(screen.Row(k).children.front()->rect, kViewX + kIndent * static_cast<float>(k + 1), y, kLabelWidth, kRow);
        }
        EXPECT_EQ(screen.rowTemplate->rect, Rect{});
        EXPECT_EQ(screen.rowTemplate->children.front()->rect, Rect{});

        screen.tree->ScrollTo(kRow * 50.0f);
        EXPECT_EQ(screen.tree->GetFirstShown(), 50u);
        EXPECT_STREQ(screen.Label(0).c_str(), "g47");
        ExpectRect(screen.Row(0).children.front()->rect, kViewX + kIndent, kViewY, kLabelWidth, kRow);
    }

    TEST_F(UITreeViewTest, ExpandingShowsWithNoLayoutAndRecyclesOnlyTheRowsThatShowAnotherNode) {
        TreeScreen screen;
        const UIElement& above = screen.Row(2);
        const UIElement& below = screen.Row(3);
        const uint32_t aboveStamp = above.recycleStamp;
        const uint32_t belowStamp = below.recycleStamp;
        const uint64_t revision = screen.canvas.GetListRevision();

        screen.tree->SetExpanded("g2"_intern, true);
        EXPECT_TRUE(screen.tree->IsExpanded("g2"_intern));
        EXPECT_FALSE(screen.Update());

        EXPECT_STREQ(screen.Label(3).c_str(), "g2.0");
        EXPECT_EQ(&screen.Row(2), &above);
        EXPECT_EQ(above.recycleStamp, aboveStamp);
        EXPECT_NE(below.recycleStamp, belowStamp);
        EXPECT_GT(screen.canvas.GetListRevision(), revision);

        screen.tree->SetExpanded("g2"_intern, false);
        EXPECT_STREQ(screen.Label(3).c_str(), "g3");
    }

    TEST_F(UITreeViewTest, NewDataOfTheSourceAndAnotherSourceShowWithNoLayout) {
        TreeScreen screen;
        screen.tree->SetExpanded("g0"_intern, true);

        screen.source->leaves = 1;
        ++screen.source->version;
        EXPECT_FALSE(screen.Update());
        EXPECT_STREQ(screen.Label(2).c_str(), "g1");

        auto other = New<GroupSource>();
        other->groups = 2;
        screen.tree->SetTreeSource(other);
        EXPECT_FALSE(screen.Update());
        ASSERT_EQ(screen.Shown(), 5u) << "g0 stays expanded by its key";
        EXPECT_STREQ(screen.Label(4).c_str(), "g1");

        screen.tree->SetTreeSource({});
        screen.Update();
        EXPECT_EQ(screen.Shown(), 0u) << "no source and no `bind`";
    }

    TEST_F(UITreeViewTest, RevealExpandsTheAncestorsAndBringsTheRowIntoView) {
        TreeScreen screen;
        const Rect view = screen.tree->rect;

        EXPECT_TRUE(screen.tree->Reveal("g50.2"_intern));
        EXPECT_TRUE(screen.tree->IsExpanded("g50"_intern));
        const UIElement* row = screen.FindShown("g50.2");
        ASSERT_NE(row, nullptr);
        EXPECT_TRUE(RectInside(row->rect, view));
        ExpectRect(row->children.front()->rect, kViewX + 2.0f * kIndent, row->rect.y, kLabelWidth, kRow);

        const float offset = screen.tree->GetOffset();
        EXPECT_TRUE(screen.tree->Reveal("g50"_intern));
        EXPECT_EQ(screen.tree->GetOffset(), offset) << "it is in view already";

        EXPECT_TRUE(screen.tree->Reveal("g3"_intern));
        const UIElement* first = screen.FindShown("g3");
        ASSERT_NE(first, nullptr);
        EXPECT_FLOAT_EQ(first->rect.y, kViewY);

        EXPECT_FALSE(screen.tree->Reveal("nothing"_intern));

        screen.source->levels = 4;
        ++screen.source->version;
        EXPECT_TRUE(screen.tree->Reveal("g7.1.0.2"_intern));
        const UIElement* deep = screen.FindShown("g7.1.0.2");
        ASSERT_NE(deep, nullptr);
        EXPECT_TRUE(RectInside(deep->rect, view));
        ExpectRect(deep->children.front()->rect, kViewX + 4.0f * kIndent, deep->rect.y, kLabelWidth, kRow);
    }

    TEST_F(UITreeViewTest, ATriangleInTheGutterPointsRightOrDownAndIsCutToTheView) {
        TreeScreen screen;
        screen.tree->SetExpanded("g1"_intern, true);
        const float side = kIndent * UITreeView::kArrowShare;
        const float depth = side * UITreeView::kArrowDepth;

        RecordingRenderer renderer;
        screen.tree->DrawOverlay(renderer);
        const float x = kViewX + kIndent * 0.5f;
        const float y = kViewY + kRow * 0.5f;
        ExpectRect(DrawnIn(renderer, kViewY), x - depth * 0.5f, y - side * 0.5f, depth, side);
        ExpectRect(DrawnIn(renderer, kViewY + kRow), x - side * 0.5f, y + kRow - depth * 0.5f, side, depth);
        EXPECT_EQ(DrawnIn(renderer, kViewY + 2.0f * kRow), Rect{}) << "a leaf has no triangle";

        screen.tree->ScrollTo(kRow * 0.5f);
        RecordingRenderer scrolled;
        screen.tree->DrawOverlay(scrolled);
        ASSERT_FALSE(scrolled.calls.empty());
        for (const DrawCall& call : scrolled.calls) {
            EXPECT_TRUE(RectInside(call.rect, screen.tree->rect));
        }
    }

    TEST_F(UITreeViewTest, ASourceWithABindResolvesTheTokensAndWithNoneLeavesThem) {
        TreeScreen screen;
        screen.rowTemplate->AddChild("Field"_intern)->AddComponent<UITextComponent>().text = "{.x} {$index}";
        screen.canvas.Invalidate();
        screen.canvas.variants.push_back(UIVariant{});  // a variant run takes the changed template
        screen.Update();
        const auto field = [&screen] { return Require(screen.Row(1).children.back()->GetComponent<UITextComponent>()).text; };
        EXPECT_STREQ(field().c_str(), "{.x} g1");

        screen.tree->bind = "lib"_intern;
        screen.canvas.Invalidate();
        screen.Update();
        EXPECT_STREQ(field().c_str(), "{lib.g1.x} g1");
        EXPECT_STREQ(screen.Label(1).c_str(), "g1") << "the source writes after the tokens";
    }

    TEST_F(UITreeViewTest, ATreeOfVariablesNamesItsFieldsByTheKeyOfTheNode) {
        UIVars& variables = CoreManager::GetUIVars();
        variables.Set("assets"_intern, 2);
        variables.Set("assets.0"_intern, 1);
        variables.Set("assets.0.name"_intern, StringView("Art"));
        variables.Set("assets.0.icon"_intern, StringView("folder"));
        variables.Set("assets.0.badge"_intern, 7);
        variables.Set("assets.0.0.name"_intern, StringView("Hero"));
        ASSERT_NO_FATAL_FAILURE(LoadScene(kVariableTreeXml));
        ASSERT_TRUE(_canvas);
        UITreeView& tree = Get<UITreeView>("Assets");
        Draw();
        const auto cell = [&tree](size_t row, size_t part) -> const UIElement& { return *tree.GetShownChildren()[row]->children[part]; };

        ASSERT_EQ(tree.GetShownChildren().size(), 2u);
        EXPECT_STREQ(ShownText(cell(0, 1)).c_str(), "Art 0");
        EXPECT_STREQ(ShownText(cell(0, 2)).c_str(), "7");
        EXPECT_EQ(Require(cell(0, 0).GetComponent<UIImageComponent>()).sprite, "folder"_intern);

        tree.SetExpanded("0"_intern, true);
        Draw();
        ASSERT_EQ(tree.GetShownChildren().size(), 3u);
        EXPECT_STREQ(ShownText(cell(1, 1)).c_str(), "Hero 0.0");
        const auto& clicker = Require(tree.GetShownChildren()[1]->GetComponent<UIInputClicker>());
        EXPECT_EQ(clicker.action, "Open-0.0"_intern);
        EXPECT_EQ(clicker.value, "0.0"_intern);
        EXPECT_FLOAT_EQ(cell(1, 0).rect.x, 10.0f + 2.0f * 24.0f);

        variables.Set("assets.0.0.name"_intern, StringView("Villain"));
        variables.Set("assets"_intern, 3);
        Draw();
        ASSERT_EQ(tree.GetShownChildren().size(), 4u);
        EXPECT_STREQ(ShownText(cell(1, 1)).c_str(), "Villain 0.0");
    }

    TEST_F(UITreeViewTest, ATreeScreenPassesTheSizeMatrix) {
        TreeScreen screen;
        screen.canvas.params = {};
        screen.tree->style.rect = {};
        screen.tree->style.rect.anchor = UIAnchor::Stretch;
        screen.rowTemplate->style.rect.height = UILength::Px(96.0f);
        screen.rowTemplate->AddComponent<UIInputClicker>();
        screen.rowTemplate->children.front()->style.rect.width = UILength::Percent(100.0f);
        screen.canvas.Invalidate();
        screen.tree->SetExpanded("g0"_intern, true);
        screen.Update();

        const Vector<UIMatrixFailure> failures = ValidateOnMatrix(screen.canvas);
        EXPECT_TRUE(failures.empty()) << DescribeMatrixFailures(failures).c_str();
    }

}  // namespace BECore::Tests
