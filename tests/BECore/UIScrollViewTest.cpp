#include <BECore/UI/UICanvasLayout.h>
#include <BECore/UI/UIDropdown.h>
#include <BECore/UI/UIInputClicker.h>
#include <BECore/UI/UIScrollView.h>
#include <Common/UICanvasRoundTrip.h>
#include <Common/UILayoutMatrix.h>
#include <Common/UITestSupport.h>
#include <gtest/gtest.h>
#include <limits>

namespace BECore::Tests {

    namespace {

        constexpr float kViewX = 100.0f;
        constexpr float kViewY = 50.0f;
        constexpr float kViewWidth = 200.0f;
        constexpr float kViewHeight = 300.0f;
        constexpr float kRow = 40.0f;
        constexpr float kSpacing = 10.0f;
        constexpr float kPadding = 5.0f;
        constexpr int kRows = 100;
        constexpr float kListExtent = kPadding + kRows * kRow + (kRows - 1) * kSpacing + kPadding;

        UILayoutContext Output(float width, float height) {
            UILayoutContext context;
            context.outputWidth = width;
            context.outputHeight = height;
            return context;
        }

        const UILayoutContext kOutput = Output(800.0f, 600.0f);

        /// A canvas at scale 1, so the rects of the elements are the numbers the test wrote down
        UICanvasLayout MakeCanvas() {
            UICanvasLayout canvas;
            canvas.params.scaleMode = CanvasScaleMode::ConstantPixelSize;
            return canvas;
        }

        void Place(UIElement& element, float x, float y, float width, float height) {
            element.style.rect.x = UILength::Px(x);
            element.style.rect.y = UILength::Px(y);
            element.style.rect.width = UILength::Px(width);
            element.style.rect.height = UILength::Px(height);
        }

        IntrusivePtr<UIScrollView> AddView(UIElement& parent, UIScrollAxis axis = UIScrollAxis::Vertical) {
            auto view = New<UIScrollView>();
            view->name = "View"_intern;
            view->scrollAxis = axis;
            Place(*view, kViewX, kViewY, kViewWidth, kViewHeight);
            parent.children.push_back(view);
            return view;
        }

        IntrusivePtr<UIElement> AddBox(UIElement& parent, float x, float y, float width, float height) {
            auto box = parent.AddChild("Box"_intern);
            Place(*box, x, y, width, height);
            return box;
        }

        void MakeStack(UIElement& element, UIStackDirection direction) {
            element.layout = UILayoutKind::Stack;
            element.style.stack.direction = direction;
            element.style.stack.spacing = kSpacing;
            element.style.stack.padding = {kPadding, kPadding, kPadding, kPadding};
        }

        /// A vertical list of kRows rows of kViewWidth, each with a child, so that a move of the subtree shows below the direct children
        IntrusivePtr<UIScrollView> AddList(UICanvasLayout& canvas) {
            auto view = AddView(*canvas.root);
            MakeStack(*view, UIStackDirection::Vertical);
            for (int i = 0; i < kRows; ++i) {
                auto row = AddBox(*view, 0.0f, 0.0f, kViewWidth, kRow);
                AddBox(*row, 2.0f, 3.0f, 20.0f, 10.0f);
            }
            return view;
        }

        void CollectRects(const UIElement& element, Vector<Rect>& rects) {
            rects.push_back(element.rect);
            for (const auto& child : element.children) {
                CollectRects(*child, rects);
            }
        }

    }  // namespace

    class UIScrollViewTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }
    };

    TEST_F(UIScrollViewTest, AStackLongerThanTheViewIsMeasuredAndShownShiftedByTheOffset) {
        UICanvasLayout canvas = MakeCanvas();
        const auto view = AddList(canvas);
        canvas.Update(kOutput);

        EXPECT_FLOAT_EQ(view->GetContentExtent(), kListExtent);
        EXPECT_FLOAT_EQ(view->GetViewExtent(), kViewHeight);
        EXPECT_FLOAT_EQ(view->GetMaxOffset(), kListExtent - kViewHeight);
        ExpectRect(view->children[0]->rect, kViewX + kPadding, kViewY + kPadding, kViewWidth, kRow);

        const uint32_t layoutRuns = canvas.GetLayoutRuns();
        view->ScrollTo(120.0f);
        EXPECT_FALSE(canvas.Update(kOutput));
        EXPECT_EQ(canvas.GetLayoutRuns(), layoutRuns) << "an offset change is no layout";
        EXPECT_FLOAT_EQ(view->GetOffset(), 120.0f);
        ExpectRect(view->children[0]->rect, kViewX + kPadding, kViewY + kPadding - 120.0f, kViewWidth, kRow);
        ExpectRect(view->children[0]->children[0]->rect, kViewX + kPadding + 2.0f, kViewY + kPadding + 3.0f - 120.0f, 20.0f, 10.0f);
        ExpectRect(view->rect, kViewX, kViewY, kViewWidth, kViewHeight);
    }

    TEST_F(UIScrollViewTest, TheOffsetIsCutToTheContent) {
        UICanvasLayout canvas = MakeCanvas();
        const auto view = AddList(canvas);
        view->ScrollTo(50.0f);
        EXPECT_FLOAT_EQ(view->GetOffset(), 0.0f) << "nothing is measured before the first layout";

        canvas.Update(kOutput);
        view->ScrollTo(-10.0f);
        EXPECT_FLOAT_EQ(view->GetOffset(), 0.0f);
        view->ScrollTo(1.0e9f);
        EXPECT_FLOAT_EQ(view->GetOffset(), view->GetMaxOffset());
        view->ScrollTo(std::numeric_limits<float>::quiet_NaN());
        EXPECT_FLOAT_EQ(view->GetOffset(), 0.0f);
    }

    TEST_F(UIScrollViewTest, AMoveAndALayoutPlaceTheSameRects) {
        UICanvasLayout canvas = MakeCanvas();
        const auto view = AddList(canvas);
        view->children[3]->active.visible = false;
        view->children[3]->style.visible = false;
        canvas.Update(kOutput);
        view->ScrollTo(333.0f);
        Vector<Rect> moved;
        CollectRects(*canvas.root, moved);

        canvas.Invalidate();
        canvas.Update(kOutput);

        EXPECT_FLOAT_EQ(view->GetOffset(), 333.0f);
        Vector<Rect> laidOut;
        CollectRects(*canvas.root, laidOut);
        ASSERT_EQ(moved.size(), laidOut.size());
        for (size_t i = 0; i < moved.size(); ++i) {
            ExpectRect(moved[i], laidOut[i]);
        }
        EXPECT_EQ(view->children[3]->rect, Rect{}) << "a hidden element stays without a rect";
        EXPECT_FLOAT_EQ(view->GetContentExtent(), kListExtent - kRow - kSpacing);
    }

    TEST_F(UIScrollViewTest, AHorizontalViewScrollsSideways) {
        UICanvasLayout canvas = MakeCanvas();
        const auto view = AddView(*canvas.root, UIScrollAxis::Horizontal);
        MakeStack(*view, UIStackDirection::Horizontal);
        for (int i = 0; i < 10; ++i) {
            AddBox(*view, 0.0f, 0.0f, kRow, kRow);
        }
        canvas.Update(kOutput);
        const float extent = kPadding + 10 * kRow + 9 * kSpacing + kPadding;
        EXPECT_FLOAT_EQ(view->GetContentExtent(), extent);
        EXPECT_FLOAT_EQ(view->GetViewExtent(), kViewWidth);

        view->ScrollTo(70.0f);
        ExpectRect(view->children[1]->rect, kViewX + kPadding + kRow + kSpacing - 70.0f, kViewY + kPadding, kRow, kRow);
    }

    TEST_F(UIScrollViewTest, AWrappingRowInAVerticalViewIsAGridThatGrowsDown) {
        UICanvasLayout canvas = MakeCanvas();
        const auto view = AddView(*canvas.root);
        MakeStack(*view, UIStackDirection::Horizontal);
        view->style.stack.wrap = true;
        // Three cells of 50 fit in a line of 190: 20 cells make 7 lines
        for (int i = 0; i < 20; ++i) {
            AddBox(*view, 0.0f, 0.0f, 50.0f, 50.0f);
        }
        canvas.Update(kOutput);

        EXPECT_FLOAT_EQ(view->GetContentExtent(), kPadding + 7 * 50.0f + 6 * kSpacing + kPadding);
        view->ScrollToItem(7);
        EXPECT_FLOAT_EQ(view->GetOffset(), 2 * (50.0f + kSpacing)) << "the third line, behind the padding";
        ExpectRect(view->children[7]->rect, kViewX + kPadding + 50.0f + kSpacing, kViewY + kPadding, 50.0f, 50.0f);
    }

    TEST_F(UIScrollViewTest, AnchorChildrenReachAsFarAsTheFarthestOne) {
        UICanvasLayout canvas = MakeCanvas();
        const auto view = AddView(*canvas.root);
        AddBox(*view, 0.0f, 500.0f, 50.0f, 50.0f);
        AddBox(*view, 0.0f, 100.0f, 50.0f, 50.0f);
        auto named = AddBox(*view, 0.0f, 0.0f, 50.0f, 50.0f);
        named->style.rect.region = "elsewhere"_intern;
        canvas.regions.Set("elsewhere"_intern, Rect{700.0f, 500.0f, 50.0f, 50.0f});
        canvas.Update(kOutput);

        EXPECT_FLOAT_EQ(view->GetContentExtent(), 550.0f) << "no padding without a stack";
        EXPECT_FLOAT_EQ(view->GetMaxOffset(), 550.0f - kViewHeight);
        ExpectRect(named->rect, kViewX, kViewY, 50.0f, 50.0f);
        view->ScrollTo(20.0f);
        ExpectRect(named->rect, kViewX, kViewY - 20.0f, 50.0f, 50.0f);
    }

    TEST_F(UIScrollViewTest, ContentThatFitsDoesNotScroll) {
        UICanvasLayout canvas = MakeCanvas();
        const auto view = AddView(*canvas.root);
        AddBox(*view, 0.0f, 0.0f, 50.0f, kViewHeight);
        canvas.Update(kOutput);

        EXPECT_FLOAT_EQ(view->GetMaxOffset(), 0.0f);
        view->ScrollTo(10.0f);
        EXPECT_FLOAT_EQ(view->GetOffset(), 0.0f);
    }

    TEST_F(UIScrollViewTest, ALayoutForAnotherShapeKeepsTheOffset) {
        UICanvasLayout canvas = MakeCanvas();
        const auto view = AddList(canvas);
        view->style.rect.height = UILength::Percent(50.0f);
        canvas.Update(kOutput);
        view->ScrollTo(1000.0f);
        const Rect row = view->children[0]->rect;

        {
            Vector<UICanvasLayout::Probe::SavedTransition> saved;
            UICanvasLayout::Probe probe(canvas, saved);
            probe.Lay(Output(800.0f, 2.0f * kListExtent + 100.0f));
            EXPECT_FLOAT_EQ(view->GetMaxOffset(), 0.0f) << "the whole list fits there";
            EXPECT_FLOAT_EQ(view->GetOffset(), 1000.0f);
        }

        EXPECT_FLOAT_EQ(view->GetOffset(), 1000.0f);
        ExpectRect(view->children[0]->rect, row);
    }

    TEST_F(UIScrollViewTest, ScrollToItemPutsTheItemAtTheStartOfTheView) {
        UICanvasLayout canvas = MakeCanvas();
        const auto view = AddList(canvas);
        view->children[2]->style.visible = false;
        canvas.Update(kOutput);

        view->ScrollToItem(5);
        EXPECT_FLOAT_EQ(view->GetOffset(), 4 * (kRow + kSpacing)) << "the hidden row takes no room";
        EXPECT_FLOAT_EQ(view->children[5]->rect.y, kViewY + kPadding);

        const float offset = view->GetOffset();
        view->ScrollToItem(2);
        view->ScrollToItem(kRows);
        EXPECT_FLOAT_EQ(view->GetOffset(), offset) << "a hidden item and one past the end move nothing";

        view->ScrollToItem(0);
        EXPECT_FLOAT_EQ(view->GetOffset(), 0.0f);
        view->ScrollToItem(kRows - 1);
        EXPECT_FLOAT_EQ(view->GetOffset(), view->GetMaxOffset()) << "the last item cannot come to the top";
    }

    TEST_F(UIScrollViewTest, TheSnapPointsOfALayoutBringAVisibleChildToTheStartOrTheMiddle) {
        UICanvasLayout canvas = MakeCanvas();
        const auto view = AddList(canvas);
        view->children[1]->active.visible = false;
        view->children[1]->style.visible = false;
        view->ScrollTo(0.0f);
        canvas.Update(kOutput);
        EXPECT_TRUE(view->GetSnapPoints().empty()) << "no snapping unless asked for";

        view->snap = UIScrollSnap::Start;
        canvas.Invalidate();
        canvas.Update(kOutput);
        ASSERT_EQ(view->GetSnapPoints().size(), static_cast<size_t>(kRows - 1));
        EXPECT_FLOAT_EQ(view->GetSnapPoints()[0], 0.0f) << "behind the leading padding";
        EXPECT_FLOAT_EQ(view->GetSnapPoints()[1], kRow + kSpacing);

        // The points are of the content: an offset does not move them
        view->ScrollTo(200.0f);
        canvas.Invalidate();
        canvas.Update(kOutput);
        EXPECT_FLOAT_EQ(view->GetSnapPoints()[1], kRow + kSpacing);

        view->snap = UIScrollSnap::Center;
        canvas.Invalidate();
        canvas.Update(kOutput);
        EXPECT_FLOAT_EQ(view->GetSnapPoints()[1], kPadding + kRow + kSpacing + kRow * 0.5f - kViewHeight * 0.5f);
    }

    TEST_F(UIScrollViewTest, APopupInsideTheViewOpensFromWhereItsHeaderIsShown) {
        UICanvasLayout canvas = MakeCanvas();
        const auto view = AddView(*canvas.root);
        AddBox(*view, 0.0f, 600.0f, 10.0f, 10.0f);
        auto dropdown = New<UIDropdown>();
        Place(*dropdown, 0.0f, 100.0f, 100.0f, kRow);
        view->children.push_back(dropdown);
        auto option = AddBox(*dropdown, 0.0f, 0.0f, 100.0f, kRow);
        option->AddComponent<UIInputClicker>();
        canvas.Update(kOutput);

        view->ScrollTo(60.0f);
        dropdown->Open();
        canvas.Invalidate();
        canvas.Update(kOutput);

        EXPECT_FLOAT_EQ(dropdown->rect.y, kViewY + 40.0f);
        EXPECT_FLOAT_EQ(option->rect.y, dropdown->rect.y + kRow);
        view->ScrollTo(50.0f);
        EXPECT_FLOAT_EQ(option->rect.y, dropdown->rect.y + kRow) << "an open list moves with its header";
    }

    TEST_F(UIScrollViewTest, AViewSavesItsAxisAndNotItsOffset) {
        XmlDeserializer deserializer;
        ASSERT_TRUE(deserializer.LoadFromString("<root><component><elements><element type=\"UIScrollView\" name=\"Side\" scrollAxis=\"Horizontal\" snap=\"Center\"/><element type=\"UIScrollView\" "
                                                "name=\"Down\"/></elements></component></root>"));
        auto canvas = New<UICanvasComponent>();
        ASSERT_TRUE(deserializer.BeginObject("component"));
        canvas->Deserialize(deserializer);
        deserializer.EndObject();
        ASSERT_FALSE(deserializer.HasErrors());

        String xml;
        const auto loaded = XmlRoundTrip(*canvas, &xml);
        ASSERT_TRUE(loaded);
        ASSERT_EQ(loaded->_elements.size(), 2u);
        const UIScrollView* side = loaded->_elements[0]->AsScrollView();
        const UIScrollView* down = loaded->_elements[1]->AsScrollView();
        ASSERT_TRUE(side && down);
        EXPECT_EQ(side->scrollAxis, UIScrollAxis::Horizontal);
        EXPECT_EQ(down->scrollAxis, UIScrollAxis::Vertical);
        EXPECT_EQ(side->snap, UIScrollSnap::Center);
        EXPECT_EQ(down->snap, UIScrollSnap::None);
        EXPECT_TRUE(down->blocksInput);
        EXPECT_EQ(xml.find("offset"), String::npos) << xml.c_str();
        ExpectSameElementXml(*canvas, *loaded);
    }

    TEST_F(UIScrollViewTest, WhatIsScrolledOutOfTheViewIsNotHitAndWhatIsBelowIs) {
        UICanvasLayout canvas = MakeCanvas();
        auto under = AddBox(*canvas.root, kViewX, 0.0f, kViewWidth, 600.0f);
        under->blocksInput = true;
        const auto view = AddList(canvas);
        for (const auto& row : view->children) {
            row->interactive = true;
        }
        canvas.Update(kOutput);
        view->ScrollTo(kRow + kSpacing);

        const float x = kViewX + 50.0f;
        EXPECT_EQ(canvas.HitTest(x, kViewY + 20.0f), view->children[1].Get());
        EXPECT_EQ(canvas.HitTest(x, kViewY - 20.0f), under.Get()) << "row 0 is above the view";
        EXPECT_EQ(canvas.HitTest(x, kViewY + kViewHeight + 20.0f), under.Get()) << "a later row is below it";
        EXPECT_EQ(canvas.PickElement(x, kViewY - 20.0f), under.Get());

        EXPECT_EQ(canvas.VisibleRect(*view->children[0]), Rect{});
        ExpectRect(canvas.VisibleRect(*view->children[1]), kViewX + kPadding, kViewY + kPadding, kViewWidth - kPadding, kRow);
        ExpectRect(canvas.VisibleRect(*under), under->rect);
        EXPECT_EQ(canvas.VisibleRect(*New<UIElement>()), Rect{}) << "not in the tree";
    }

    TEST_F(UIScrollViewTest, AViewInAViewShowsWhatBothLeave) {
        UICanvasLayout canvas = MakeCanvas();
        const auto outer = AddView(*canvas.root);
        auto inner = AddView(*outer, UIScrollAxis::Horizontal);
        Place(*inner, 0.0f, 280.0f, kViewWidth, 100.0f);
        auto card = AddBox(*inner, 150.0f, 0.0f, 100.0f, 100.0f);
        card->interactive = true;
        canvas.Update(kOutput);

        ExpectRect(canvas.VisibleRect(*card), kViewX + 150.0f, kViewY + 280.0f, 50.0f, 20.0f);
        EXPECT_EQ(canvas.HitTest(kViewX + 160.0f, kViewY + 290.0f), card.Get());
        EXPECT_EQ(canvas.HitTest(kViewX + 160.0f, kViewY + 320.0f), nullptr) << "inside the inner view, below the outer one";
    }

    TEST_F(UIScrollViewTest, ThePopupOfAnElementInAViewIsNotCut) {
        UICanvasLayout canvas = MakeCanvas();
        const auto view = AddView(*canvas.root);
        auto dropdown = New<UIDropdown>();
        Place(*dropdown, 0.0f, kViewHeight - kRow, 100.0f, kRow);
        view->children.push_back(dropdown);
        auto option = AddBox(*dropdown, 0.0f, 0.0f, 100.0f, kRow);
        option->AddComponent<UIInputClicker>();
        dropdown->Open();
        canvas.Update(kOutput);

        ASSERT_GE(option->rect.y, kViewY + kViewHeight);
        EXPECT_EQ(canvas.HitTest(option->rect.x + 5.0f, option->rect.y + 5.0f), option.Get());
        ExpectRect(canvas.VisibleRect(*option), option->rect);
    }

    TEST_F(UIScrollViewTest, TheThumbSaysHowMuchOfTheContentIsShownAndWhere) {
        UICanvasLayout canvas = MakeCanvas();
        const auto view = AddView(*canvas.root);
        AddBox(*view, 0.0f, 0.0f, kViewWidth, 2.0f * kViewHeight);
        canvas.Update(kOutput);

        constexpr float kTrack = kViewHeight - 2.0f * UIScrollView::kThumbMargin;
        constexpr float kLength = kTrack * 0.5f;
        constexpr float kLeft = kViewX + kViewWidth - UIScrollView::kThumbMargin - UIScrollView::kThumbThickness;
        constexpr float kTop = kViewY + UIScrollView::kThumbMargin;
        ExpectRect(view->GetThumbRect(), kLeft, kTop, UIScrollView::kThumbThickness, kLength);
        view->ScrollTo(view->GetMaxOffset() * 0.5f);
        ExpectRect(view->GetThumbRect(), kLeft, kTop + kLength * 0.5f, UIScrollView::kThumbThickness, kLength);
        view->ScrollTo(view->GetMaxOffset());
        ExpectRect(view->GetThumbRect(), kLeft, kTop + kLength, UIScrollView::kThumbThickness, kLength);

        view->BeginDrag();
        view->Drag(50.0f);
        ASSERT_GT(view->GetOffset(), view->GetMaxOffset());
        ExpectRect(view->GetThumbRect(), kLeft, kTop + kLength, UIScrollView::kThumbThickness, kLength);
    }

    TEST_F(UIScrollViewTest, TheThumbOfAHorizontalViewRunsAlongItsFoot) {
        UICanvasLayout canvas = MakeCanvas();
        const auto view = AddView(*canvas.root, UIScrollAxis::Horizontal);
        AddBox(*view, 0.0f, 0.0f, 2.0f * kViewWidth, kViewHeight);
        canvas.Update(kOutput);

        ExpectRect(view->GetThumbRect(), kViewX + UIScrollView::kThumbMargin, kViewY + kViewHeight - UIScrollView::kThumbMargin - UIScrollView::kThumbThickness,
                   (kViewWidth - 2.0f * UIScrollView::kThumbMargin) * 0.5f, UIScrollView::kThumbThickness);
    }

    TEST_F(UIScrollViewTest, TheModeSaysWhetherThereIsABar) {
        UICanvasLayout canvas = MakeCanvas();
        const auto view = AddList(canvas);
        canvas.Update(kOutput);
        const float inStrip = kViewX + kViewWidth - UIScrollView::kThumbStripWidth * 0.5f;

        EXPECT_FLOAT_EQ(view->GetThumbRect().h, UIScrollView::kMinThumbLength) << "a long list keeps a thumb that can be taken";
        EXPECT_EQ(view->GetThumbOpacity(), 0.0f) << "Auto: nothing moved";
        EXPECT_FALSE(view->IsOnThumbStrip(inStrip, kViewY + 100.0f)) << "a bar that does not show takes no press";

        view->scrollBar = UIScrollBarMode::Always;
        EXPECT_EQ(view->GetThumbOpacity(), 1.0f);
        EXPECT_TRUE(view->IsOnThumbStrip(inStrip, kViewY + 100.0f));
        EXPECT_FALSE(view->IsOnThumbStrip(kViewX + kViewWidth - UIScrollView::kThumbStripWidth - 1.0f, kViewY + 100.0f));
        EXPECT_FALSE(view->IsOnThumbStrip(inStrip, kViewY - 1.0f));

        view->scrollBar = UIScrollBarMode::Never;
        EXPECT_TRUE(view->GetThumbRect().IsEmpty());
        EXPECT_EQ(view->GetThumbOpacity(), 0.0f);

        view->scrollBar = UIScrollBarMode::Always;
        view->children.resize(2);
        canvas.Invalidate();
        canvas.Update(kOutput);
        EXPECT_TRUE(view->GetThumbRect().IsEmpty()) << "content that fits";
        EXPECT_EQ(view->GetThumbOpacity(), 0.0f);
    }

    TEST_F(UIScrollViewTest, APageWithAListInItPassesTheSizeMatrix) {
        UICanvasLayout canvas;
        canvas.params.minScale = 0.7f;
        auto page = New<UIScrollView>();
        page->style.rect.anchor = UIAnchor::Stretch;
        page->style.rect.margin = {16.0f, 16.0f, 16.0f, 16.0f};
        MakeStack(*page, UIStackDirection::Vertical);
        page->style.stack.crossAlign = UIStackAlign::Stretch;
        canvas.root->children.push_back(page);
        auto list = New<UIScrollView>();
        list->scrollAxis = UIScrollAxis::Horizontal;
        list->style.rect.height = UILength::Px(100.0f);
        MakeStack(*list, UIStackDirection::Horizontal);
        page->children.push_back(list);
        for (int i = 0; i < 20; ++i) {
            AddBox(*list, 0.0f, 0.0f, 120.0f, 90.0f)->interactive = true;
            AddBox(*page, 0.0f, 0.0f, 0.0f, 60.0f)->interactive = true;
        }

        const Vector<UIMatrixFailure> failures = ValidateOnMatrix(canvas);
        EXPECT_TRUE(failures.empty()) << DescribeMatrixFailures(failures).c_str();

        list->children[0]->style.rect.height = UILength::Px(120.0f);
        canvas.Invalidate();
        EXPECT_TRUE(HasIssue(ValidateOnMatrix(canvas), UILayoutIssueKind::OutsideScrollView)) << "a card taller than its list cannot be reached";
    }

}  // namespace BECore::Tests
