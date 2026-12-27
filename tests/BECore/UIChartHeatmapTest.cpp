#include <BECore/GameManager/CoreManager.h>
#include <BECore/Memory/FrameArena.h>
#include <BECore/UI/UIChartComponent.h>
#include <BECore/UI/UIChartData.h>
#include <BECore/UI/UIChartHeatmap.h>
#include <BECore/UI/UITransitionDraw.h>
#include <Common/AllocCheck.h>
#include <Common/Printers.h>
#include <Common/RecordingRenderer.h>
#include <Common/UIInputEvents.h>
#include <Common/UITestSupport.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        /// The colours of the scale make the red of a cell its level
        constexpr const char* kXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main" viewWidth="640" viewHeight="480"><nodes>
    <node name="Hud" layer="10"><components>
      <component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize">
        <elements>
          <element type="UIElement" name="Chart" x="100" y="100" width="400" height="300">
            <components>
              <component type="UIChartComponent" heatmap="heat" lowColor="0,0,0,255" highColor="63,0,0,255" gridColor="1,2,3,255" axisColor="4,5,6,255" zoom="Both">
                <series><item data="foxes" label="Foxes" color="200,10,10,255" mode="Points"/></series>
              </component>
            </components>
          </element>
        </elements>
      </component>
    </components></node>
  </nodes></scene>
</scenes></SceneManager>)";

        constexpr Color kGridLine{1, 2, 3, 255};
        constexpr Color kAxis{4, 5, 6, 255};
        /// A snapped edge is this far at most from the place the mapping gives it: half a pixel, and the hair a rect reaches past its edges
        constexpr float kPixel = 0.5f + 1.0f / 128.0f + kRectTolerance;

        const PoolString kHeat = "heat"_intern;

        struct Line {
            String name;
            String value;

            bool operator==(const Line&) const = default;
        };

        bool IsCellColor(const Color& color) {
            return color.g == 0 && color.b == 0 && color.a == 255 && color.r < UIChartHeatmap::kLevels;
        }

        struct FilledPixels {
            int left = 0;
            int top = 0;
            int right = 0;
            int bottom = 0;
        };

        /// What SDL's software renderer fills for a rect in output pixels: x, y, w and h are each cut to a whole number
        FilledPixels Filled(const Rect& area) {
            const int left = static_cast<int>(area.x);
            const int top = static_cast<int>(area.y);
            return {left, top, left + static_cast<int>(area.w), top + static_cast<int>(area.h)};
        }

        /// The cut loses no pixel of @p area, whose sides are whole numbers give or take a float's error
        void ExpectKeepsItsPixels(const Rect& area) {
            for (const float side : {area.x, area.y, area.w, area.h}) {
                EXPECT_EQ(static_cast<long>(side), std::lround(side)) << side;
            }
        }

    }  // namespace

    class UIChartHeatmapTest : public UISceneFixture {
    protected:
        void SetUp() override {
            UISceneFixture::SetUp();
            ASSERT_NO_FATAL_FAILURE(LoadScene(kXml));
            ASSERT_TRUE(_canvas);
        }

        UIChartComponent& Chart() {
            return ComponentOf<UIChartComponent>("Chart");
        }

        static void Make(uint32_t columns, uint32_t rows, const Optional<UIChartArea>& area = {}) {
            ASSERT_EQ(CoreManager::GetUIChartData().MakeGrid(kHeat, columns, rows, area), UIChartResult::Ok);
        }

        static void Set(uint32_t column, uint32_t row, double value) {
            ASSERT_EQ(CoreManager::GetUIChartData().SetCell(kHeat, column, row, value), UIChartResult::Ok);
        }

        Span<const UIChartHeatmap::Cell> Cells() {
            return Chart().GetHeatmap().GetCells();
        }

        Vector<uint8_t> Levels() {
            Vector<uint8_t> levels;
            for (const UIChartHeatmap::Cell& cell : Cells()) {
                levels.push_back(cell.level);
            }
            return levels;
        }

        const UIChartMath::Mapping& Map() {
            return Chart().GetMapping();
        }

        /// The middle of the data point (@p x, @p y) on screen, in canvas units, which are the output pixels here
        Vec2 At(double x, double y) {
            return {Map().X(x), Map().Y(y)};
        }

        void MoveTo(Vec2 at) {
            CoreManager::GetUIInput().DispatchMouseMotion(Motion(at.x, at.y));
            Draw();
        }

        Vector<Line> Lines() {
            Vector<Line> found;
            Chart().GetReadout().ForEachLine([&found](StringView name, StringView value) { found.push_back({String(name.data(), name.size()), String(value.data(), value.size())}); });
            return found;
        }

        /// The texts of a role, with their rects
        Vector<String> TextsOf(UIChartTextRole wanted, Rect* area = nullptr) {
            Vector<String> found;
            Chart().ForEachText([&](UIChartTextRole role, StringView text, const Rect& placed) {
                if (role == wanted) {
                    found.push_back(String(text.data(), text.size()));
                    if (area != nullptr) {
                        *area = placed;
                    }
                }
            });
            return found;
        }

        /// The place of the first draw of a rect of @p color in the calls, or of the last one
        Optional<size_t> CallOf(const Color& color, bool last = false) const {
            Optional<size_t> found;
            for (size_t i = 0; i < _renderer->calls.size(); ++i) {
                const DrawCall& call = _renderer->calls[i];
                if (call.kind == DrawKind::Rect && call.color.r == color.r && call.color.g == color.g && call.color.b == color.b && (last || !found)) {
                    found = i;
                }
            }
            return found;
        }

        void ExpectCellAt(const UIChartHeatmap::Cell& cell, double x0, double x1, double y0, double y1) {
            EXPECT_NEAR(cell.area.x, Map().X(x0), kPixel);
            EXPECT_NEAR(cell.area.x + cell.area.w, Map().X(x1), kPixel);
            EXPECT_NEAR(cell.area.y, Map().Y(y1), kPixel);
            EXPECT_NEAR(cell.area.y + cell.area.h, Map().Y(y0), kPixel);
        }

        /// Each cell of a grid whose neighbours differ is a rect of its own: what was drawn of them and of the levels of the scale shares every edge
        void ExpectNoSeams(uint32_t columns, uint32_t rows) const {
            Vector<Rect> drawn;
            for (const DrawCall& call : _renderer->calls) {
                if (call.kind == DrawKind::Rect && IsCellColor(call.color)) {
                    drawn.push_back(call.rect);
                }
            }
            ASSERT_EQ(drawn.size(), columns * rows + UIChartHeatmap::kLevels) << "the cells, then the levels of the scale";
            for (const Rect& area : drawn) {
                ExpectKeepsItsPixels(area);
            }
            for (size_t i = 0; i < columns * rows; ++i) {
                if (i % columns + 1 < columns) {
                    EXPECT_EQ(Filled(drawn[i]).right, Filled(drawn[i + 1]).left) << "cell " << i;
                }
                if (i + columns < columns * rows) {
                    EXPECT_EQ(Filled(drawn[i + columns]).bottom, Filled(drawn[i]).top) << "cell " << i;
                }
            }
            for (size_t i = columns * rows; i + 1 < drawn.size(); ++i) {
                EXPECT_EQ(Filled(drawn[i + 1]).bottom, Filled(drawn[i]).top) << "level " << i - columns * rows;
            }
        }
    };

    TEST_F(UIChartHeatmapTest, CellsAreRectsOnTheAxesWithSharedEdgesUnderThem) {
        Make(3, 2);
        for (uint32_t row = 0; row < 2; ++row) {
            for (uint32_t column = 0; column < 3; ++column) {
                Set(column, row, row * 3 + column);
            }
        }
        Draw();

        const Span<const UIChartHeatmap::Cell> cells = Cells();
        ASSERT_EQ(cells.size(), 6u);
        EXPECT_EQ(Map().x.max, 3.0) << "the area of the grid is the data of the axes";
        EXPECT_EQ(Map().y.max, 2.0);
        for (size_t i = 0; i < cells.size(); ++i) {
            const double column = static_cast<double>(i % 3);
            const double row = static_cast<double>(i / 3);
            ExpectCellAt(cells[i], column, column + 1.0, row, row + 1.0);
        }
        // Values 0 to 5 on a scale of their own: the ends take the colours of the ends
        EXPECT_EQ(cells[0].level, 0);
        EXPECT_EQ(cells[5].level, UIChartHeatmap::kLevels - 1);
        EXPECT_LT(cells[1].level, cells[2].level);

        const Optional<size_t> gridLine = CallOf(kGridLine, true);
        const Optional<size_t> axis = CallOf(kAxis);
        const Color third{cells[2].level, 0, 0, 255};
        const Optional<size_t> cell = CallOf(third);
        ASSERT_TRUE(gridLine && axis && cell);
        EXPECT_LT(*gridLine, *cell);
        EXPECT_LT(*cell, *axis);
    }

    TEST_F(UIChartHeatmapTest, NeighbouringCellsAndScaleLevelsLeaveNoSeamAtAFractionalScale) {
        constexpr uint32_t kColumns = 23;
        constexpr uint32_t kRows = 17;
        Make(kColumns, kRows);
        for (uint32_t i = 0; i < kColumns * kRows; ++i) {
            // Two levels in turn, so that every cell is a rect of its own
            Set(i % kColumns, i / kColumns, i % 2);
        }
        _canvas->_space = CanvasSpace::SceneView;

        // The view of 640 x 480 fitted into these: a scale of 1.25 with half a pixel left of the view, and one of 1.5 with half a pixel above it
        for (const Vec2 output : {Vec2{801.0f, 600.0f}, Vec2{960.0f, 721.0f}}) {
            _renderer->width = output.x;
            _renderer->height = output.y;
            Draw();

            SCOPED_TRACE(output.x);
            ExpectNoSeams(kColumns, kRows);
        }
    }

    TEST_F(UIChartHeatmapTest, NeighboursLeaveNoSeamWhileATransitionScalesTheChart) {
        constexpr uint32_t kColumns = 23;
        constexpr uint32_t kRows = 17;
        Make(kColumns, kRows);
        for (uint32_t i = 0; i < kColumns * kRows; ++i) {
            Set(i % kColumns, i / kColumns, i % 2);
        }
        Draw();

        for (const float scale : {0.95f, 0.8f}) {
            SCOPED_TRACE(scale);
            UITransition::Evaluated evaluated;
            evaluated.scale = scale;
            _renderer->ClearCalls();
            _renderer->SetViewTransform(UITransition::Compose(ViewTransform{}, CentreOf(El("Chart").rect), evaluated));
            Chart().DrawSelf(*_renderer, El("Chart"));

            ExpectNoSeams(kColumns, kRows);
        }
    }

    TEST(UIChartHeatmapPixelsTest, ARectLeftOfAndAboveTheOutputKeepsItsPixels) {
        constexpr float kOrigin = -200.5f;  // canvas 0 in output pixels
        UIChartHeatmap heatmap;
        heatmap.BuildBar({10.0f, 10.0f, 20.0f, 128.0f}, {1.0f, {0.5f, 0.5f}, {kOrigin - 0.5f, kOrigin - 0.5f}});
        RecordingRenderer renderer;
        heatmap.DrawBar(renderer, Color{0, 0, 0, 255}, Color{63, 0, 0, 255});

        ASSERT_EQ(renderer.calls.size(), UIChartHeatmap::kLevels);
        for (const DrawCall& call : renderer.calls) {
            ExpectKeepsItsPixels({call.rect.x + kOrigin, call.rect.y + kOrigin, call.rect.w, call.rect.h});
        }
    }

    TEST_F(UIChartHeatmapTest, NeighboursOfOneLevelAreOneRectAndAnUnsetCellIsNone) {
        Make(5, 1);
        Set(0, 0, 1.0);
        Set(1, 0, 1.0);
        Set(2, 0, 1.0);
        Set(4, 0, 2.0);
        Draw();

        const Span<const UIChartHeatmap::Cell> cells = Cells();
        ASSERT_EQ(cells.size(), 2u);
        ExpectCellAt(cells[0], 0.0, 3.0, 0.0, 1.0);
        ExpectCellAt(cells[1], 4.0, 5.0, 0.0, 1.0);
    }

    TEST_F(UIChartHeatmapTest, CellsSmallerThanAPixelShowTheMeanOfABlockOfThem) {
        Make(UIChartData::kMaxGridSide, 4);
        for (uint32_t column = 0; column < UIChartData::kMaxGridSide; ++column) {
            for (uint32_t row = 0; row < 4; ++row) {
                Set(column, row, column % 2 == 0 ? 0.0 : 10.0);
            }
        }
        Chart().valueMin = 0.0;
        Chart().valueMax = 10.0;
        Draw();

        const Span<const UIChartHeatmap::Cell> cells = Cells();
        ASSERT_FALSE(cells.empty());
        EXPECT_LE(cells.size(), 4u * (static_cast<size_t>(Map().plot.w) + 1));
        for (const UIChartHeatmap::Cell& cell : cells) {
            EXPECT_GE(cell.area.w, 1.0f - kRectTolerance);
            // A sample of one cell would be an end of the scale; a block holds as many of one as of the other, give or take one
            EXPECT_GT(cell.level, UIChartHeatmap::kLevels / 3);
            EXPECT_LT(cell.level, UIChartHeatmap::kLevels * 2 / 3);
        }
    }

    TEST_F(UIChartHeatmapTest, AZoomCutsTheCellsToThePlot) {
        Make(16, 16);
        for (uint32_t i = 0; i < 16 * 16; ++i) {
            Set(i % 16, i / 16, i);
        }
        Draw();
        const size_t whole = Cells().size();
        const Rect plot = Map().plot;

        CoreManager::GetUIInput().DispatchMouseWheel(WheelTurn(plot.x + plot.w * 0.5f, plot.y + plot.h * 0.5f, 0.0f, 4.0f));
        Draw();

        ASSERT_TRUE(Chart().IsViewMoved());
        ASSERT_FALSE(Cells().empty());
        EXPECT_LT(Cells().size(), whole);
        float left = Map().plot.x + Map().plot.w;
        for (const UIChartHeatmap::Cell& cell : Cells()) {
            EXPECT_TRUE(RectInside(cell.area, Map().plot, kPixel));
            left = std::min(left, cell.area.x);
        }
        EXPECT_NEAR(left, Map().plot.x, kPixel) << "a cell that goes past the edge is cut to it, not left out";
    }

    TEST_F(UIChartHeatmapTest, TheAreaOfTheGridJoinsTheDataOfTheSeries) {
        ASSERT_EQ(CoreManager::GetUIChartData().Add("foxes"_intern, 5.0, 40.0), UIChartResult::Ok);
        Make(2, 2, UIChartArea{-10.0, 30.0, 0.0, 20.0});
        Draw();

        const UIChartComponent::Ranges ranges = Chart().ResolveRanges();
        EXPECT_EQ(ranges.x.min, -10.0);
        EXPECT_EQ(ranges.x.max, 30.0);
        EXPECT_EQ(ranges.y.min, 0.0);
        EXPECT_EQ(ranges.y.max, 40.0);
        EXPECT_TRUE(Cells().empty()) << "no cell is set";
    }

    TEST_F(UIChartHeatmapTest, TheScaleBesideThePlotNamesItsEndsAndFollowsTheCellsAndTheFields) {
        Make(2, 1);
        Set(0, 0, 2.0);
        Set(1, 0, 8.0);
        Draw();

        const Span<const UIChartHeatmap::Cell> bar = Chart().GetHeatmap().GetBar();
        ASSERT_EQ(bar.size(), UIChartHeatmap::kLevels);
        EXPECT_GE(bar[0].area.x, Map().plot.x + Map().plot.w);
        EXPECT_GT(bar[0].area.y, bar[UIChartHeatmap::kLevels - 1].area.y) << "the lower end at the bottom";
        Rect low;
        Rect high;
        EXPECT_EQ(TextsOf(UIChartTextRole::ScaleMin, &low), (Vector<String>{"2"}));
        EXPECT_EQ(TextsOf(UIChartTextRole::ScaleMax, &high), (Vector<String>{"8"}));
        EXPECT_GT(low.y, high.y);
        EXPECT_TRUE(RectInside(low, El("Chart").rect));
        EXPECT_TRUE(RectInside(high, El("Chart").rect));

        Set(1, 0, 12.0);
        Draw();
        EXPECT_EQ(TextsOf(UIChartTextRole::ScaleMax), (Vector<String>{"12"}));

        Chart().valueMin = -4.0;
        Chart().valueMax = 100.0;
        Draw();
        EXPECT_EQ(TextsOf(UIChartTextRole::ScaleMin), (Vector<String>{"-4"}));
        EXPECT_EQ(TextsOf(UIChartTextRole::ScaleMax), (Vector<String>{"100"}));

        const float plot = Map().plot.w;
        Chart().legend = false;
        Draw();
        EXPECT_TRUE(Chart().GetHeatmap().GetBar().empty());
        EXPECT_TRUE(TextsOf(UIChartTextRole::ScaleMin).empty());
        EXPECT_GT(Map().plot.w, plot);
    }

    TEST_F(UIChartHeatmapTest, AChartWithNoRoomForTheScaleLeavesItOut) {
        Make(2, 2);
        Set(0, 0, 1.0);
        El("Chart").style.rect.width = UILength::Px(60.0f);
        _canvas->Invalidate();
        Draw();

        EXPECT_TRUE(Chart().GetHeatmap().GetBar().empty());
        EXPECT_TRUE(TextsOf(UIChartTextRole::ScaleMax).empty());
        EXPECT_FALSE(Cells().empty());
    }

    TEST_F(UIChartHeatmapTest, AValueOutsideTheScaleTakesItsEndAndOneValueGivesOneColour) {
        Make(3, 1);
        Set(0, 0, -5.0);
        Set(1, 0, 3.0);
        Set(2, 0, 50.0);
        Chart().valueMin = 2.0;
        Chart().valueMax = 4.0;
        Draw();
        EXPECT_EQ(Levels(), (Vector<uint8_t>{0, UIChartHeatmap::kLevels / 2, UIChartHeatmap::kLevels - 1}));

        Chart().valueMin.reset();
        Chart().valueMax.reset();
        Set(0, 0, 7.0);
        Set(1, 0, 7.0);
        Set(2, 0, 7.0);
        Draw();
        EXPECT_EQ(Levels(), (Vector<uint8_t>{0}));
    }

    TEST_F(UIChartHeatmapTest, TheScaleTakesFixedEndsAndTheSetCellsForTheOthers) {
        constexpr float kUnset = std::numeric_limits<float>::quiet_NaN();
        const float cells[] = {kUnset, 3.0f, 9.0f};
        const float none[] = {kUnset};
        const auto ends = [](const Optional<UIChartMath::Range>& scale) { return scale ? Vector<double>{scale->min, scale->max} : Vector<double>{}; };

        EXPECT_EQ(ends(UIChartHeatmap::ResolveScale(cells, {}, {})), (Vector<double>{3, 9}));
        EXPECT_EQ(ends(UIChartHeatmap::ResolveScale(cells, 0.0, {})), (Vector<double>{0, 9}));
        EXPECT_EQ(ends(UIChartHeatmap::ResolveScale(cells, {}, 100.0)), (Vector<double>{3, 100}));
        EXPECT_EQ(ends(UIChartHeatmap::ResolveScale(cells, 20.0, {})), (Vector<double>{20, 20})) << "the cells lie below the fixed end";
        EXPECT_EQ(ends(UIChartHeatmap::ResolveScale(cells, 8.0, 1.0)), (Vector<double>{1, 8}));
        EXPECT_EQ(ends(UIChartHeatmap::ResolveScale(none, {}, 5.0)), (Vector<double>{5, 5}));
        EXPECT_TRUE(ends(UIChartHeatmap::ResolveScale(none, {}, {})).empty());
    }

    TEST_F(UIChartHeatmapTest, TheCellUnderThePointerIsReadWithTheSeries) {
        ASSERT_EQ(CoreManager::GetUIChartData().Add("foxes"_intern, 0.5, 1.5), UIChartResult::Ok);
        Make(2, 2);
        Set(0, 0, 4.0);
        Set(1, 1, 6.0);
        Draw();

        MoveTo(At(1.7, 1.2));
        EXPECT_EQ(Lines(), (Vector<Line>{{"", "1.7"}, {"heat", "6"}, {"Foxes", "1.5"}}));
        size_t marks = 0;
        Chart().GetReadout().ForEachMark([&marks](Vec2, const Color&) { ++marks; });
        EXPECT_EQ(marks, 1u) << "the cell has no mark";

        Set(1, 1, 5.0);
        Draw();
        EXPECT_EQ(Lines(), (Vector<Line>{{"", "1.7"}, {"heat", "5"}, {"Foxes", "1.5"}}));

        MoveTo(At(1.5, 0.5));  // an unset cell
        EXPECT_EQ(Lines(), (Vector<Line>{{"", "1.5"}, {"Foxes", "1.5"}}));
    }

    TEST_F(UIChartHeatmapTest, TheFarEdgeOfTheAreaBelongsToTheLastCell) {
        Make(4, 2, UIChartArea{0.0, 8.0, 0.0, 2.0});
        const UIChartGrid grid = CoreManager::GetUIChartData().ReadGrid(kHeat);

        const Optional<UIChartHeatmap::Index> far = UIChartHeatmap::FindCell(grid, 8.0, 2.0);
        ASSERT_TRUE(far);
        EXPECT_EQ(far->column, 3u);
        EXPECT_EQ(far->row, 1u);
        EXPECT_FALSE(UIChartHeatmap::FindCell(grid, 8.5, 1.0));
        EXPECT_FALSE(UIChartHeatmap::FindCell(grid, 1.0, -0.5));
        EXPECT_FALSE(UIChartHeatmap::FindCell({}, 0.0, 0.0));
    }

    TEST_F(UIChartHeatmapTest, ASteadyFrameAndOneWithNewValuesAllocateNothing) {
        constexpr uint32_t kSide = 8;
        constexpr int kWarmUpFrames = 12;
        constexpr int kMeasuredFrames = 24;
        Make(kSide, kSide);
        for (uint32_t i = 0; i < kSide * kSide; ++i) {
            Set(i % kSide, i / kSide, i % 3);
        }
        const auto draw = [this] {
            _renderer->ClearCalls();
            _manager->DrawAll();
            FrameArena::Advance();
        };
        draw();
        MoveTo(At(1.5, 1.5));
        int frame = 0;
        // Values that move cells between levels, so that runs split and join; the ends of the scale stay
        const auto change = [&frame, &draw] {
            ++frame;
            for (uint32_t column = 1; column < kSide; ++column) {
                Set(column, 1, (column * frame) % 3);
            }
            draw();
        };
        for (int i = 0; i < kWarmUpFrames; ++i) {
            change();
        }
        draw();
        const uint32_t builds = Chart().GetBuildCount();
        draw();
        EXPECT_EQ(Chart().GetBuildCount(), builds) << "nothing moved";

        ExpectNoAllocations([&] {
            for (int i = 0; i < kMeasuredFrames; ++i) {
                change();
                draw();
            }
        });
        EXPECT_EQ(Chart().GetBuildCount(), builds + kMeasuredFrames);
    }

}  // namespace BECore::Tests
