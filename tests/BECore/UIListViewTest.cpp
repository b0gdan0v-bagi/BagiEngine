#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Reflection/XmlSerializer.h>
#include <BECore/UI/UICanvasLayout.h>
#include <BECore/UI/UIDrawList.h>
#include <BECore/UI/UIListView.h>
#include <BECore/UI/UIScreenContent.h>
#include <BECore/UI/UITextComponent.h>
#include <BECore/UI/UITransitionComponent.h>
#include <Common/RecordingRenderer.h>
#include <Common/UITestSupport.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr float kViewX = 10.0f;
        constexpr float kViewY = 20.0f;
        constexpr float kViewWidth = 200.0f;
        constexpr float kViewHeight = 300.0f;
        constexpr float kItem = 50.0f;
        constexpr float kSpacing = 10.0f;
        constexpr float kPadding = 5.0f;
        constexpr float kPitch = kItem + kSpacing;
        constexpr float kItemWidth = kViewWidth - 2.0f * kPadding;
        constexpr size_t kWindow = 6;  // the rows that can show in the view: ceil(300 / 60) + 1
        constexpr Color kItemColor{40, 80, 120, 255};

        /// Remembers what was bound where; an odd item hides its label
        class RecordingSource : public UIListSource {
        public:
            uint32_t count = 0;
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
                if (!item.children.empty()) {
                    item.children.front()->style.visible = index % 2 == 0;
                }
            }
        };

        UILayoutContext Output(float width, float height) {
            UILayoutContext context;
            context.outputWidth = width;
            context.outputHeight = height;
            return context;
        }

        const UILayoutContext kOutput = Output(800.0f, 600.0f);

        void Size(UIElement& element, float width, float height) {
            element.style.rect.width = UILength::Px(width);
            element.style.rect.height = UILength::Px(height);
        }

        /// A canvas at scale 1 with one list in it, whose template is a button-sized plate with a label
        struct ListScreen {
            UICanvasLayout canvas;
            IntrusivePtr<UIListView> list = New<UIListView>();
            IntrusivePtr<UIElement> itemTemplate;
            IntrusivePtr<RecordingSource> source = New<RecordingSource>();

            explicit ListScreen(uint32_t count) {
                canvas.params.scaleMode = CanvasScaleMode::ConstantPixelSize;
                list->name = "Heroes"_intern;
                list->style.rect.x = UILength::Px(kViewX);
                list->style.rect.y = UILength::Px(kViewY);
                Size(*list, kViewWidth, kViewHeight);
                list->style.stack.spacing = kSpacing;
                list->style.stack.padding = {kPadding, kPadding, kPadding, kPadding};
                canvas.root->children.push_back(list);

                itemTemplate = list->AddChild("Item"_intern);
                Size(*itemTemplate, 0.0f, kItem);
                itemTemplate->color = kItemColor;
                itemTemplate->blocksInput = true;
                auto label = itemTemplate->AddChild("Label"_intern);
                Size(*label, 30.0f, 20.0f);
                label->color = kWhite;

                source->count = count;
                list->SetSource(source);
            }

            void Lay() {
                canvas.Invalidate();
                canvas.Update(kOutput);
            }

            [[nodiscard]] UIElement& Item(size_t k) const {
                return *list->GetShownChildren()[k];
            }
            [[nodiscard]] size_t Shown() const {
                return list->GetShownChildren().size();
            }
            [[nodiscard]] uint32_t IndexOf(size_t k) const {
                const auto found = source->bound.find(&Item(k));
                return found == source->bound.end() ? ~0u : found->second;
            }
        };

        size_t CountDrawEntries(UICanvasLayout& canvas) {
            UIDrawList drawList;
            drawList.Rebuild(*canvas.root);
            return drawList.Entries().size();
        }

    }  // namespace

    class UIListViewTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }
    };

    TEST_F(UIListViewTest, AThousandItemsMakeAsMuchAsTen) {
        ListScreen ten(10);
        ten.Lay();
        ListScreen thousand(1000);
        thousand.Lay();

        EXPECT_EQ(ten.Shown(), kWindow);
        EXPECT_EQ(thousand.Shown(), kWindow);
        EXPECT_EQ(thousand.source->binds, kWindow);
        EXPECT_EQ(CountDrawEntries(thousand.canvas), CountDrawEntries(ten.canvas));
        EXPECT_FLOAT_EQ(thousand.list->GetContentExtent(), 2.0f * kPadding + 1000.0f * kPitch - kSpacing);
    }

    TEST_F(UIListViewTest, TheFirstWindowIsPlacedByTheIndexAndTheTemplateNowhere) {
        ListScreen screen(1000);
        screen.Lay();

        ASSERT_EQ(screen.Shown(), kWindow);
        for (size_t k = 0; k < kWindow; ++k) {
            const float y = kViewY + kPadding + static_cast<float>(k) * kPitch;
            EXPECT_EQ(screen.IndexOf(k), k);
            ExpectRect(screen.Item(k).rect, kViewX + kPadding, y, kItemWidth, kItem);
            if (k % 2 == 0) {
                ExpectRect(screen.Item(k).children.front()->rect, kViewX + kPadding, y, 30.0f, 20.0f);
            } else {
                EXPECT_EQ(screen.Item(k).children.front()->rect, Rect{}) << "the source hid the label of this item";
            }
        }
        EXPECT_EQ(screen.itemTemplate->rect, Rect{});
        EXPECT_EQ(screen.itemTemplate->children.front()->rect, Rect{});
    }

    TEST_F(UIListViewTest, AVariantStandsOverWhatTheSourceHides) {
        ListScreen screen(4);
        UIElementOverride hide;
        hide.element = "Label"_intern;
        hide.visible = false;
        UIVariant variant;
        variant.overrides.push_back(hide);
        screen.canvas.variants.push_back(variant);
        screen.Lay();

        ASSERT_EQ(screen.Shown(), 4u);
        for (size_t k = 0; k < screen.Shown(); ++k) {
            EXPECT_FALSE(screen.Item(k).children.front()->active.visible) << k;
        }
    }

    TEST_F(UIListViewTest, AHorizontalListRunsSidewaysAndTakesTheHeightOfTheView) {
        ListScreen screen(100);
        screen.list->scrollAxis = UIScrollAxis::Horizontal;
        Size(*screen.itemTemplate, 40.0f, 0.0f);
        screen.Lay();

        ASSERT_EQ(screen.Shown(), 5u);  // ceil(200 / 50) + 1
        ExpectRect(screen.Item(2).rect, kViewX + kPadding + 2.0f * 50.0f, kViewY + kPadding, 40.0f, kViewHeight - 2.0f * kPadding);
        EXPECT_FLOAT_EQ(screen.list->GetContentExtent(), 2.0f * kPadding + 100.0f * 50.0f - kSpacing);
    }

    TEST_F(UIListViewTest, AGridFitsItsColumnsAndEndsWithAPartialRow) {
        ListScreen screen(7);
        screen.list->style.rect.width = UILength::Px(220.0f);
        screen.list->style.stack.wrap = true;
        Size(*screen.itemTemplate, 60.0f, kItem);
        screen.Lay();

        EXPECT_EQ(screen.list->GetColumns(), 3u);
        ASSERT_EQ(screen.Shown(), 7u);
        ExpectRect(screen.Item(2).rect, kViewX + kPadding + 2.0f * 70.0f, kViewY + kPadding, 60.0f, kItem);
        ExpectRect(screen.Item(6).rect, kViewX + kPadding, kViewY + kPadding + 2.0f * kPitch, 60.0f, kItem);
        EXPECT_FLOAT_EQ(screen.list->GetContentExtent(), 2.0f * kPadding + 3.0f * kPitch - kSpacing);
    }

    TEST_F(UIListViewTest, NoItemsAndFewerThanAWindow) {
        ListScreen screen(0);
        screen.Lay();
        EXPECT_EQ(screen.Shown(), 0u);
        EXPECT_EQ(screen.list->GetContentExtent(), 0.0f);

        screen.source->count = 3;
        screen.Lay();
        EXPECT_EQ(screen.Shown(), 3u);
        EXPECT_EQ(screen.list->GetMaxOffset(), 0.0f);
    }

    TEST_F(UIListViewTest, ATemplateWithNoSizeAndAHiddenViewMakeNoItems) {
        ListScreen flat(100);
        Size(*flat.itemTemplate, 0.0f, 0.0f);
        flat.Lay();
        EXPECT_EQ(flat.Shown(), 0u);

        ListScreen grid(100);
        grid.list->style.stack.wrap = true;
        grid.Lay();
        EXPECT_EQ(grid.Shown(), 0u) << "a grid needs a width of its item too";

        ListScreen hidden(100);
        hidden.list->style.visible = false;
        hidden.Lay();
        EXPECT_EQ(hidden.Shown(), 0u);
        EXPECT_EQ(hidden.source->binds, 0u);
    }

    TEST_F(UIListViewTest, TheDrawIsClippedAndAPointReachesAnItemInTheViewOnly) {
        ListScreen screen(1000);
        screen.Lay();

        RecordingRenderer renderer;
        UIDrawList drawList;
        drawList.Rebuild(*screen.canvas.root);
        drawList.Draw(renderer, 0.0, CoreManager::GetUIThemes());
        size_t items = 0;
        for (const DrawCall& call : renderer.calls) {
            if (call.color.r == kItemColor.r && call.color.g == kItemColor.g && call.color.b == kItemColor.b) {
                ++items;
                ASSERT_TRUE(call.clip.has_value());
                ExpectRect(*call.clip, kViewX, kViewY, kViewWidth, kViewHeight);
            }
        }
        EXPECT_EQ(items, kWindow);

        const float inSixth = kViewY + kPadding + 5.0f * kPitch + 1.0f;  // past the foot of the view
        ASSERT_GT(inSixth, kViewY + kViewHeight);
        EXPECT_EQ(screen.canvas.HitTest(100.0f, inSixth), nullptr);
        const float inSecond = kViewY + kPadding + kPitch + 30.0f;
        EXPECT_EQ(screen.canvas.HitTest(100.0f, inSecond), &screen.Item(1));
        EXPECT_EQ(screen.canvas.PickElement(100.0f, inSecond), screen.list.Get()) << "an item is nothing an editor can edit";
    }

    TEST_F(UIListViewTest, TheValidatorChecksTheItemsAndNotTheTemplate) {
        ListScreen screen(1000);
        screen.itemTemplate->interactive = true;  // the template has no rect: walked, it would be too small to touch
        screen.Lay();
        EXPECT_TRUE(screen.canvas.Validate({}).empty());

        screen.list->style.stack.wrap = true;
        Size(*screen.itemTemplate, kViewWidth + 40.0f, kItem);
        screen.Lay();
        const Vector<UILayoutIssue> issues = screen.canvas.Validate({});
        ASSERT_FALSE(issues.empty());
        for (const UILayoutIssue& issue : issues) {
            EXPECT_EQ(issue.kind, UILayoutIssueKind::OutsideScrollView);
        }
    }

    TEST_F(UIListViewTest, AFileHoldsTheTemplateAndNoItem) {
        constexpr const char* kXml = R"(<ui><elements>
  <element type="UIListView" name="Heroes" bind="heroes" width="200" height="300" spacing="8">
    <children><element type="UIElement" name="Item" height="72" color="10,20,30,255"/></children>
  </element>
</elements></ui>)";
        XmlDeserializer deserializer;
        ASSERT_TRUE(deserializer.LoadFromString(kXml));
        UIScreenContent content;
        content.Deserialize(deserializer);
        ASSERT_FALSE(deserializer.HasErrors());
        ASSERT_EQ(content.elements.size(), 1u);
        auto* list = content.elements.front()->AsListView();
        ASSERT_NE(list, nullptr);
        EXPECT_EQ(list->bind, "heroes"_intern);
        const auto save = [&content] {
            XmlSerializer serializer;
            EXPECT_TRUE(serializer.BeginObject("ui"));
            content.Serialize(serializer);
            serializer.EndObject();
            return serializer.SaveToString();
        };
        const String authored = save();

        auto source = New<RecordingSource>();
        source->count = 1000;
        list->SetSource(source);
        UICanvasLayout canvas;
        canvas.root->children.push_back(content.elements.front());
        canvas.Update(kOutput);
        ASSERT_GT(list->GetShownChildren().size(), 0u);

        EXPECT_STREQ(save().c_str(), authored.c_str());
    }

    TEST_F(UIListViewTest, ATemplateEditMakesNewItemsAndAnotherEditKeepsThem) {
        ListScreen screen(1000);
        screen.Lay();
        const IntrusivePtr<UIElement> first(&screen.Item(0));

        const uint32_t binds = screen.source->binds;
        screen.Lay();
        EXPECT_EQ(&screen.Item(0), first.Get());
        EXPECT_EQ(screen.source->binds, binds + kWindow) << "bound again";

        screen.itemTemplate->style.rect.height = UILength::Px(100.0f);
        screen.Lay();
        EXPECT_NE(&screen.Item(0), first.Get());
        ExpectRect(screen.Item(1).rect, kViewX + kPadding, kViewY + kPadding + 110.0f, kItemWidth, 100.0f);
    }

    TEST_F(UIListViewTest, ALayoutForAnotherShapeGivesTheItemsBack) {
        ListScreen screen(1000);
        screen.list->style.rect.height = UILength::Percent(50.0f);
        screen.canvas.Update(kOutput);
        const size_t live = screen.Shown();
        const Rect last = screen.Item(live - 1).rect;

        {
            Vector<UICanvasLayout::Probe::SavedTransition> saved;
            UICanvasLayout::Probe probe(screen.canvas, saved);
            probe.Lay(Output(800.0f, 1200.0f));
            EXPECT_GT(screen.Shown(), live);
        }

        ASSERT_EQ(screen.Shown(), live);
        ExpectRect(screen.Item(live - 1).rect, last);
        EXPECT_EQ(screen.IndexOf(live - 1), live - 1);
    }

    TEST_F(UIListViewTest, AProbeOutlivesTheItemsItSavedTheTransitionsOf) {
        ListScreen screen(1000);
        screen.itemTemplate->components.push_back(New<UITransitionComponent>());
        screen.Lay();

        Vector<UICanvasLayout::Probe::SavedTransition> saved;
        {
            UICanvasLayout::Probe probe(screen.canvas, saved);
            probe.Lay(kOutput);
            screen.itemTemplate->style.rect.height = UILength::Px(100.0f);
            probe.Lay(kOutput);
        }

        EXPECT_TRUE(saved.empty());
        ExpectRect(screen.Item(1).rect, kViewX + kPadding, kViewY + kPadding + 110.0f, kItemWidth, 100.0f);
    }

}  // namespace BECore::Tests
