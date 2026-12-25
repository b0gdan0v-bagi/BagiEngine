#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/UIInput.h>
#include <BECore/Time/Time.h>
#include <BECore/UI/UIDropdown.h>
#include <BECore/UI/UITable.h>
#include <BECore/UI/UITableColumnComponent.h>
#include <BECore/UI/UIVars.h>
#include <Common/Require.h>
#include <Common/UIInputEvents.h>
#include <Common/UILayoutMatrix.h>
#include <Common/UITestSupport.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr double kFrame = 1.0 / 64.0;  // a binary fraction, so the game clock adds it up exactly
        constexpr int kFrameLimit = 1000;
        constexpr float kWidth = 200.0f;
        constexpr float kHeight = 300.0f;
        constexpr float kHeader = 50.0f;
        constexpr float kRow = 100.0f;
        constexpr float kColumns = 450.0f;  // three of 150
        constexpr int kRows = 100;
        constexpr float kMaxAcross = kColumns - kWidth;
        constexpr float kMaxDown = static_cast<float>(kRows) * kRow - (kHeight - kHeader);

        // "Table" at (0, 0, 200 x 300): a header of three columns of 150 over rows of 100, a button in the first and in the last cell of a row. A click on a row picks it; the first and the last
        // column sort
        constexpr const char* kSceneXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Hud" layer="10"><components>
      <component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize">
        <elements>
          <element type="UITable" name="Table" bind="tableRows" sortBind="tableSort" sortAction="SortRows" selectionBind="tableRow" x="0" y="0" width="200" height="300" scrollBar="Always" scrollAxis="Vertical" snap="Start">
            <children>
              <element type="UIElement" name="Header" height="50">
                <children>
                  <element type="UIElement" name="a" width="150"><components><component type="UITableColumnComponent" sortKey="a"/></components></element>
                  <element type="UIElement" name="b" width="150"><components><component type="UITableColumnComponent"/></components></element>
                  <element type="UIElement" name="c" width="150"><components><component type="UITableColumnComponent" sortKey="c" resizable="false"/></components></element>
                </children>
              </element>
              <element type="UIElement" name="Row" height="100">
                <components><component type="UIInputClicker" action="Pick" value="$index"/></components>
                <children>
                  <element type="UIElement" name="First"><components><component type="UIInputClicker" action="First" value="$index"/></components></element>
                  <element type="UIElement" name="Second" color="40,40,40,255"/>
                  <element type="UIElement" name="Third"><components><component type="UIInputClicker" action="Third" value="$index"/></components></element>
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

    class UITableInputTest : public UISceneFixture {
    protected:
        void SetUp() override {
            UISceneFixture::SetUp();
            CoreManager::GetTime().Reset();
            CoreManager::GetUIVars().Set("tableRows"_intern, kRows);
            ASSERT_NO_FATAL_FAILURE(LoadScene(kSceneXml));
            ASSERT_TRUE(_canvas);
            Frame();
        }

        void TearDown() override {
            UISceneFixture::TearDown();
            CoreManager::GetTime().Reset();
        }

        UITable& Table() const {
            return Get<UITable>("Table");
        }
        UIElement& Header() const {
            return *Table().GetShownChildren()[0];
        }
        UIListView& Body() const {
            return Require(Table().GetShownChildren()[1]->AsListView());
        }
        /// The row of the body at place @p k of the shown ones
        UIElement& Row(size_t k) const {
            return *Body().GetShownChildren()[k];
        }

        void Frame() {
            CoreManager::GetTime().Advance(kFrame);
            Draw();
        }

        /// Frames until neither view moves
        void Settle() {
            for (int frame = 0; frame < kFrameLimit && (Table().GetMotion().IsMoving() || Body().GetMotion().IsMoving()); ++frame) {
                Frame();
            }
            Frame();
        }

        static UIInput& Input() {
            return CoreManager::GetUIInput();
        }

        void Drag(Vec2 from, Vec2 to) {
            Input().DispatchMouseButtonDown(Button(from.x, from.y, true));
            Input().DispatchMouseMotion(Motion(to.x, to.y, SDL_BUTTON_LMASK));
            Frame();
            Input().DispatchMouseButtonUp(Button(to.x, to.y, false));
            Settle();
        }

        static void Click(float x, float y) {
            Input().DispatchMouseButtonDown(Button(x, y, true));
            Input().DispatchMouseButtonUp(Button(x, y, false));
        }

        /// The click on the header cell @p column, scrolled into view
        void ClickHeader(size_t column) {
            const Rect& cell = Header().children[column]->rect;
            Click(std::clamp(cell.x + cell.w * 0.5f, 0.0f, kWidth - 1.0f), cell.y + cell.h * 0.5f);
        }

        void SetSort(const char* value) {
            CoreManager::GetUIVars().Set("tableSort"_intern, value);
            Frame();
        }

        /// How many of the draws of the last frame are a filled rect within @p area that is narrower than it: what an arrow is made of
        size_t ArrowStrips(const Rect& area) const {
            return static_cast<size_t>(std::count_if(_renderer->calls.begin(), _renderer->calls.end(), [&area](const DrawCall& call) {
                return call.kind == DrawKind::Rect && call.rect.w < area.w * 0.5f && call.rect.h < area.h * 0.5f && call.rect.x >= area.x && call.rect.x + call.rect.w <= area.x + area.w &&
                       call.rect.y >= area.y && call.rect.y + call.rect.h <= area.y + area.h;
            }));
        }

        /// A point in the strip at the right edge of the header cell @p column
        Vec2 Edge(size_t column) const {
            const Rect& cell = Header().children[column]->rect;
            return {cell.x + cell.w - UITableColumnComponent::kResizeStripWidth * 0.5f, cell.y + cell.h * 0.5f};
        }

        /// The header cell @p column and the cells under it are @p width wide, and the next column starts where it ends
        void ExpectColumnWidth(size_t column, float width) const {
            SCOPED_TRACE(column);
            EXPECT_FLOAT_EQ(Header().children[column]->rect.w, width);
            EXPECT_FLOAT_EQ(Row(0).children[column]->rect.w, width);
            EXPECT_FLOAT_EQ(Table().GetColumnWidth(Header().children[column]->name), width);
            if (column + 1 < Header().children.size()) {
                EXPECT_FLOAT_EQ(Header().children[column + 1]->rect.x, Header().children[column]->rect.x + width);
                EXPECT_FLOAT_EQ(Row(0).children[column + 1]->rect.x, Header().children[column + 1]->rect.x);
            }
        }

        /// The header is where the columns of the rows are, and at the top of the table
        void ExpectHeaderOverTheColumns() const {
            EXPECT_FLOAT_EQ(Header().rect.x, -Table().GetOffset());
            EXPECT_FLOAT_EQ(Header().rect.y, 0.0f);
            EXPECT_FLOAT_EQ(Row(0).rect.x, Header().rect.x);
            EXPECT_FLOAT_EQ(Row(0).children[2]->rect.x, Header().children[2]->rect.x);
        }
    };

    TEST_F(UITableInputTest, ADragOrAWheelMovesOneAxisAndTheHeaderStaysOnTop) {
        Drag({150.0f, 200.0f}, {50.0f, 195.0f});
        const float across = Table().GetOffset();
        EXPECT_GT(across, 0.0f);
        EXPECT_FLOAT_EQ(Body().GetOffset(), 0.0f);
        ExpectHeaderOverTheColumns();

        Drag({100.0f, 250.0f}, {105.0f, 100.0f});
        const float down = Body().GetOffset();
        EXPECT_GT(down, 0.0f);
        EXPECT_FLOAT_EQ(Table().GetOffset(), across);
        ExpectHeaderOverTheColumns();

        // The header is no part of the rows' view: a vertical drag on it moves nothing
        Drag({100.0f, 40.0f}, {100.0f, 5.0f});
        EXPECT_FLOAT_EQ(Body().GetOffset(), down);
        EXPECT_FLOAT_EQ(Table().GetOffset(), across);

        Input().DispatchMouseWheel(WheelTurn(100.0f, 200.0f, -1.0f, 0.0f));
        Settle();
        EXPECT_LT(Table().GetOffset(), across);
        EXPECT_FLOAT_EQ(Body().GetOffset(), down);
        ExpectHeaderOverTheColumns();

        const float turned = Table().GetOffset();
        Input().DispatchMouseWheel(WheelTurn(100.0f, 200.0f, 0.0f, -1.0f));
        Settle();
        EXPECT_GT(Body().GetOffset(), down);
        EXPECT_FLOAT_EQ(Table().GetOffset(), turned);
        ExpectHeaderOverTheColumns();
    }

    // No rows can take the turn there, so the table gets it
    TEST_F(UITableInputTest, AVerticalWheelTurnsTheColumnsOverTheHeaderAndOverRowsThatAllFit) {
        Input().DispatchMouseWheel(WheelTurn(100.0f, kHeader * 0.5f, 0.0f, -1.0f));
        Settle();
        EXPECT_FLOAT_EQ(Table().GetOffset(), UIScrollModel::kWheelStep);
        EXPECT_FLOAT_EQ(Body().GetOffset(), 0.0f);
        ExpectHeaderOverTheColumns();

        CoreManager::GetUIVars().Set("tableRows"_intern, 2);
        Frame();
        Input().DispatchMouseWheel(WheelTurn(100.0f, kHeader + kRow * 0.5f, 0.0f, -1.0f));
        Settle();
        EXPECT_FLOAT_EQ(Table().GetOffset(), 2.0f * UIScrollModel::kWheelStep);
        EXPECT_FLOAT_EQ(Body().GetOffset(), 0.0f);
        ExpectHeaderOverTheColumns();
    }

    TEST_F(UITableInputTest, TheBarOfTheRowsStaysAtTheVisibleEdgeAndIsDragged) {
        const float edge = kWidth - UIScrollView::kThumbMargin - UIScrollView::kThumbThickness;
        for (const float offset : {0.0f, 100.0f, kMaxAcross}) {
            SCOPED_TRACE(offset);
            Table().ScrollTo(offset);
            EXPECT_FLOAT_EQ(Body().GetThumbRect().x, edge);
        }

        const Rect thumb = Body().GetThumbRect();
        Drag({thumb.x + 1.0f, thumb.y + 2.0f}, {thumb.x + 1.0f, thumb.y + 82.0f});
        EXPECT_GT(Body().GetOffset(), kRow) << "a thumb moves the content faster than the pointer";
        EXPECT_FLOAT_EQ(Table().GetOffset(), kMaxAcross);
    }

    TEST_F(UITableInputTest, TheBarOfTheTableTurnsHeaderAndRowsTogether) {
        const Rect thumb = Table().GetThumbRect();
        ASSERT_FALSE(thumb.IsEmpty());
        Drag({thumb.x + 2.0f, thumb.y + 1.0f}, {thumb.x + 200.0f, thumb.y + 1.0f});

        EXPECT_FLOAT_EQ(Table().GetOffset(), kMaxAcross);
        EXPECT_FLOAT_EQ(Body().GetOffset(), 0.0f);
        ExpectHeaderOverTheColumns();
    }

    TEST_F(UITableInputTest, AButtonOfACellIsPressedWhereItIsShown) {
        ActionLog log;
        const float y = kHeader + kRow * 0.5f;
        Click(350.0f, y);  // the last column is out of the table
        EXPECT_EQ(log.Total(), 0u);

        Table().ScrollTo(kMaxAcross);
        Frame();
        Click(350.0f - kMaxAcross, y);
        ASSERT_EQ(log.Total(), 1u);
        EXPECT_EQ(log.LastAction(), "Third"_intern);
        EXPECT_EQ(log.LastValue(), "0"_intern);

        EXPECT_TRUE(_canvas->GetLayout().VisibleRect(*Row(0).children[0]).IsEmpty()) << "the first column is scrolled out";
    }

    TEST_F(UITableInputTest, AClickOnASortableHeaderAsksForTheOtherWayOfWhatTheVariableSays) {
        ActionLog log;
        ClickHeader(0);
        ASSERT_EQ(log.Total(), 1u);
        EXPECT_EQ(log.LastAction(), "SortRows"_intern);
        EXPECT_EQ(log.LastValue(), "a"_intern);
        ClickHeader(0);
        EXPECT_EQ(log.LastValue(), "a"_intern) << "the table sorts nothing: the variable says how the rows are";

        SetSort("a");
        ClickHeader(0);
        EXPECT_EQ(log.LastValue(), "-a"_intern);
        SetSort("-a");
        ClickHeader(0);
        EXPECT_EQ(log.LastValue(), "a"_intern);

        const size_t asked = log.Total();
        ClickHeader(1);  // no sort key
        EXPECT_EQ(log.Total(), asked);
    }

    // `ui_click` presses the middle of a cell, which the resize strip of a narrow one must leave alone
    TEST_F(UITableInputTest, TheMiddleOfANarrowHeaderCellStillSorts) {
        ActionLog log;
        for (const float width : {UITableColumnComponent::kResizeStripWidth * 2.0f, UITable::kMinColumnWidth}) {
            SCOPED_TRACE(width);
            ASSERT_TRUE(Table().SetColumnWidth("a"_intern, width));
            Frame();
            const size_t asked = log.Total();
            ClickHeader(0);
            EXPECT_EQ(log.Total(), asked + 1);
        }
    }

    TEST_F(UITableInputTest, TheHeaderCellOfTheSortedColumnIsSelectedAndDrawsItsDirection) {
        const Rect cell = Header().children[0]->rect;
        EXPECT_FALSE(Header().children[0]->selected);
        EXPECT_EQ(ArrowStrips(cell), 0u);

        for (const char* sort : {"a", "-a"}) {
            SCOPED_TRACE(sort);
            SetSort(sort);
            EXPECT_TRUE(Header().children[0]->selected);
            EXPECT_FALSE(Header().children[2]->selected);
            EXPECT_EQ(ArrowStrips(cell), static_cast<size_t>(UIDropdown::kArrowRows));
        }

        SetSort("c");
        EXPECT_FALSE(Header().children[0]->selected);
        EXPECT_TRUE(Header().children[2]->selected);
    }

    TEST_F(UITableInputTest, TheRowOfTheVariableIsSelectedThroughRecycling) {
        ActionLog log;
        Click(175.0f, kHeader + kRow * 1.5f);  // the second cell, which takes no click of its own
        ASSERT_EQ(log.Total(), 1u);
        EXPECT_EQ(log.LastAction(), "Pick"_intern);
        EXPECT_EQ(log.LastValue(), "1"_intern);
        Click(50.0f, kHeader + kRow * 0.5f);  // the button of the first cell, not the row under it
        ASSERT_EQ(log.Total(), 2u);
        EXPECT_EQ(log.LastAction(), "First"_intern);

        const auto selected = [this] {
            Vector<uint32_t> indexes;
            for (size_t k = 0; k < Body().GetShownChildren().size(); ++k) {
                if (Row(k).selected) {
                    indexes.push_back(Body().GetFirstShown() + static_cast<uint32_t>(k));
                }
            }
            return indexes;
        };
        EXPECT_TRUE(selected().empty());

        CoreManager::GetUIVars().Set("tableRow"_intern, 41);
        for (const size_t top : {size_t{40}, size_t{0}, size_t{41}}) {
            SCOPED_TRACE(top);
            Table().ScrollToItem(top);
            Frame();
            EXPECT_EQ(selected(), top == 0 ? Vector<uint32_t>{} : Vector<uint32_t>{41});
        }
    }

    namespace {

        /// Gives rows with no `bind` of the table
        class CountSource : public UIListSource {
        public:
            [[nodiscard]] uint32_t GetCount() const override {
                return 5;
            }
            [[nodiscard]] uint64_t GetVersion() const override {
                return 0;
            }
            void BindItem(uint32_t /*index*/, UIElement& /*item*/) override {}
        };

    }  // namespace

    TEST_F(UITableInputTest, TheRowsOfASourceAreSelectedByTheSameVariable) {
        Table().bind = {};
        Table().SetSource(New<CountSource>());
        _canvas->Invalidate();
        CoreManager::GetUIVars().Set("tableRow"_intern, 1);
        Frame();

        EXPECT_FALSE(Row(0).selected);
        EXPECT_TRUE(Row(1).selected);
    }

    // The table places a new width with no canvas layout, so rows that are new in the same frame would get no draw list
    TEST_F(UITableInputTest, RowsThatComeWithANewColumnWidthAreDrawn) {
        // The rows whose colored cell is in the draws of the last frame
        const auto drawnRows = [this] {
            size_t rows = 0;
            for (size_t k = 0; k < Body().GetShownChildren().size(); ++k) {
                const Rect& cell = Row(k).children[1]->rect;
                rows += std::any_of(_renderer->calls.begin(), _renderer->calls.end(),
                                    [&cell](const DrawCall& call) { return call.kind == DrawKind::Rect && call.rect.x == cell.x && call.rect.y == cell.y && call.rect.w == cell.w; });
            }
            return rows;
        };
        CoreManager::GetUIVars().Set("tableRows"_intern, 1);
        Frame();
        ASSERT_EQ(drawnRows(), 1u);

        CoreManager::GetUIVars().Set("tableRows"_intern, 3);
        ASSERT_TRUE(Table().SetColumnWidth("a"_intern, 60.0f));
        Frame();
        EXPECT_EQ(drawnRows(), 3u);

        CoreManager::GetUIVars().Set("tableRows"_intern, 1);
        Frame();
        ASSERT_EQ(drawnRows(), 1u);

        Table().SetSource(New<CountSource>());
        ASSERT_TRUE(Table().SetColumnWidth("a"_intern, 90.0f));
        Frame();
        ASSERT_GT(Body().GetShownChildren().size(), 1u);
        EXPECT_EQ(drawnRows(), Body().GetShownChildren().size());
    }

    TEST_F(UITableInputTest, ADragOfAHeaderEdgeResizesTheColumnAndSortsNothing) {
        ActionLog log;
        const uint32_t layouts = _canvas->GetLayout().GetLayoutRuns();
        const Vec2 edge = Edge(0);
        Input().DispatchMouseButtonDown(Button(edge.x, edge.y, true));
        Input().DispatchMouseMotion(Motion(edge.x - 40.0f, edge.y, SDL_BUTTON_LMASK));
        Frame();
        ExpectColumnWidth(0, 110.0f);  // live, while the pointer is held
        Input().DispatchMouseButtonUp(Button(edge.x - 40.0f, edge.y, false));
        Settle();

        EXPECT_EQ(log.Total(), 0u);
        EXPECT_FLOAT_EQ(Table().GetOffset(), 0.0f) << "the drag of the edge is not the table's";
        EXPECT_EQ(_canvas->GetLayout().GetLayoutRuns(), layouts) << "the table places its parts alone";
        EXPECT_FLOAT_EQ(Header().children[0]->style.rect.width.value, 150.0f) << "what was authored stays";

        // A click on the edge sorts nothing either, one off it still does
        Click(Edge(0).x, edge.y);
        EXPECT_EQ(log.Total(), 0u);
        ClickHeader(0);
        EXPECT_EQ(log.Total(), 1u);
    }

    TEST_F(UITableInputTest, AResizedColumnKeepsToItsLimitsAndStaysSoUntilItIsReset) {
        Header().children[0]->style.rect.minWidth = UILength::Px(100.0f);
        Header().children[0]->style.rect.maxWidth = UILength::Px(180.0f);
        _canvas->Invalidate();
        Frame();

        Drag(Edge(0), {0.0f, 25.0f});
        ExpectColumnWidth(0, 100.0f);
        Drag(Edge(0), {199.0f, 25.0f});
        ExpectColumnWidth(0, 180.0f);

        EXPECT_TRUE(Table().SetColumnWidth("b"_intern, 1.0f));
        Frame();
        ExpectColumnWidth(1, UITable::kMinColumnWidth);

        Table().ScrollToItem(40);
        _canvas->Invalidate();
        Frame();
        ExpectColumnWidth(0, 180.0f);

        Table().ResetColumnWidth("b"_intern);
        Frame();
        ExpectColumnWidth(1, 150.0f);
        EXPECT_FALSE(Table().SetColumnWidth("nobody"_intern, 100.0f));
    }

    TEST_F(UITableInputTest, AColumnThatIsNotResizableScrollsTheTableByItsEdge) {
        Table().ScrollTo(kMaxAcross);
        Frame();
        const Vec2 edge = Edge(2);
        Drag(edge, {edge.x + 40.0f, edge.y});

        ExpectColumnWidth(2, 150.0f);
        EXPECT_LT(Table().GetOffset(), kMaxAcross);
    }

    TEST_F(UITableInputTest, ADragOfTheHeaderOffTheEdgeScrollsTheTable) {
        Drag({100.0f, 25.0f}, {40.0f, 25.0f});

        EXPECT_GT(Table().GetOffset(), 0.0f);
        ExpectColumnWidth(0, 150.0f);
    }

    TEST_F(UITableInputTest, AFillColumnTakesWhatAResizedNeighbourLeaves) {
        Header().children[1]->style.rect.width = {};
        Header().children[2]->style.rect.width = UILength::Px(20.0f);
        Header().children[2]->style.rect.minWidth = UILength::Px(20.0f);
        _canvas->Invalidate();
        Frame();
        ExpectColumnWidth(1, kWidth - 150.0f - 20.0f);

        EXPECT_TRUE(Table().SetColumnWidth("a"_intern, 60.0f));
        Frame();
        ExpectColumnWidth(1, kWidth - 60.0f - 20.0f);

        // A motion of a held edge that goes only down leaves a fill column a fill column
        const Vec2 edge = Edge(1);
        Drag(edge, {edge.x, edge.y + 5.0f});
        EXPECT_TRUE(Table().SetColumnWidth("a"_intern, 90.0f));
        Frame();
        ExpectColumnWidth(1, kWidth - 90.0f - 20.0f);
    }

    TEST_F(UITableInputTest, ScrollToItemBringsARowUp) {
        Table().ScrollTo(100.0f);
        Table().ScrollToItem(40);
        Frame();

        EXPECT_FLOAT_EQ(Body().GetOffset(), 40.0f * kRow);
        EXPECT_FLOAT_EQ(Table().GetOffset(), 100.0f);
        EXPECT_EQ(Body().GetFirstShown(), 40u);
        EXPECT_FLOAT_EQ(Row(0).rect.y, kHeader);
        ExpectHeaderOverTheColumns();

        Table().ScrollToItem(kRows - 1);
        EXPECT_FLOAT_EQ(Body().GetOffset(), kMaxDown);
    }

    namespace {

        constexpr const char* kScreenSceneXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Hud" layer="10"><components>
      <component type="UICanvasComponent" space="Screen" scaleMode="ScaleWithScreen" referenceWidth="800" referenceHeight="600" minScale="1">
        <elements>
          <element type="UITable" name="Scores" bind="tableRows" anchor="Stretch" spacing="4">
            <children>
              <element type="UIElement" name="Header" height="64" spacing="4">
                <children>
                  <element type="UIElement" name="name" flex="1" minWidth="160"><components><component type="UIInputClicker" action="SortName"/></components></element>
                  <element type="UIElement" name="score" width="30%" minWidth="120"/>
                  <element type="UIElement" name="buy" width="140"/>
                </children>
              </element>
              <element type="UIElement" name="Row" height="64">
                <components><component type="UIInputClicker" action="PickRow" value="$index"/></components>
                <children>
                  <element type="UIElement" name="Name"><components><component type="UITextComponent" text="{.name}"/></components></element>
                  <element type="UIElement" name="Score"/>
                  <element type="UIElement" name="Buy"><components><component type="UIInputClicker" action="Buy" value="$index"/></components></element>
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

    TEST_F(UITableInputTest, ATableScreenPassesTheSizeMatrix) {
        ASSERT_NO_FATAL_FAILURE(LoadScene(kScreenSceneXml));
        ASSERT_TRUE(_canvas);
        Frame();
        ASSERT_GT(Require(Get<UITable>("Scores").GetShownChildren()[1]->AsListView()).GetShownChildren().size(), 0u);

        const auto failures = ValidateOnMatrix(_canvas->GetLayout());
        EXPECT_TRUE(failures.empty()) << DescribeMatrixFailures(failures).c_str();
    }

}  // namespace BECore::Tests
