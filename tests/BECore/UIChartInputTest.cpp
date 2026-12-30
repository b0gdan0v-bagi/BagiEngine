#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/PointerId.h>
#include <BECore/Memory/FrameArena.h>
#include <BECore/UI/UIChartComponent.h>
#include <BECore/UI/UIChartData.h>
#include <BECore/UI/UIScrollView.h>
#include <Common/AllocCheck.h>
#include <Common/Printers.h>
#include <Common/UIInputEvents.h>
#include <Common/UILayoutMatrix.h>
#include <Common/UITestSupport.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        /// A chart over a button, a button beside it and a chart at the top of a page that scrolls
        constexpr const char* kXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Hud" layer="10"><components>
      <component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize">
        <elements>
          <element type="UIElement" name="Under" x="100" y="100" width="400" height="300">
            <components><component type="UIInputClicker" action="under"/></components>
          </element>
          <element type="UIElement" name="Chart" x="100" y="100" width="400" height="300">
            <components>
              <component type="UIChartComponent">
                <series>
                  <item data="foxes" label="Foxes" color="200,10,10,255"/>
                  <item data="rabbits" color="10,200,10,255" mode="Points"/>
                </series>
              </component>
            </components>
          </element>
          <element type="UIElement" name="Beside" x="100" y="450" width="200" height="50">
            <components><component type="UIInputClicker" action="beside"/></components>
          </element>
          <element type="UIScrollView" name="Page" x="520" y="0" width="260" height="300" layout="Stack" direction="Vertical">
            <children>
              <element type="UIElement" name="Small" width="260" height="200">
                <components><component type="UIChartComponent"><series><item data="foxes"/></series></component></components>
              </element>
              <element type="UIElement" name="Tail" width="260" height="400"/>
            </children>
          </element>
        </elements>
      </component>
    </components></node>
  </nodes></scene>
</scenes></SceneManager>)";

        /// A chart that takes wheel and drag and fills whatever screen it is on
        constexpr const char* kAdaptiveXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Hud" layer="10"><components>
      <component type="UICanvasComponent" space="Screen">
        <elements>
          <element type="UIElement" name="Chart" anchor="Stretch">
            <components><component type="UIChartComponent" zoom="Both"><series><item data="foxes"/></series></component></components>
          </element>
        </elements>
      </component>
    </components></node>
  </nodes></scene>
</scenes></SceneManager>)";

        constexpr Color kFoxes{200, 10, 10, 255};
        constexpr Color kRabbits{10, 200, 10, 255};
        constexpr uint32_t kFinger = kFingerPointerBase;

        struct Line {
            String name;
            String value;

            bool operator==(const Line&) const = default;
        };

    }  // namespace

    class UIChartInputTest : public UISceneFixture {
    protected:
        void SetUp() override {
            UISceneFixture::SetUp();
            ASSERT_NO_FATAL_FAILURE(LoadScene(kXml));
            ASSERT_TRUE(_canvas);
            Add("foxes"_intern, 0.0, 1.0);
            Add("foxes"_intern, 10.0, 5.0);
            Add("foxes"_intern, 20.0, 3.0);
            Add("rabbits"_intern, 5.0, 2.0);
            Add("rabbits"_intern, 15.0, 4.0);
            Draw();
        }

        UIChartComponent& Chart(const char* name = "Chart") {
            return ComponentOf<UIChartComponent>(name);
        }

        static void Add(PoolString name, double x, double y) {
            ASSERT_EQ(CoreManager::GetUIChartData().Add(name, x, y), UIChartResult::Ok);
        }

        /// Where the chart puts the point (@p x, @p y), in canvas units, which are the output pixels here
        Vec2 At(double x, double y, const char* name = "Chart") {
            const UIChartMath::Mapping& map = Chart(name).GetMapping();
            return {map.X(x), map.Y(y)};
        }

        void MoveTo(Vec2 at, uint32_t which = 0, SDL_MouseButtonFlags held = 0) {
            SDL_MouseMotionEvent event = Motion(at.x, at.y, held);
            event.which = which;
            CoreManager::GetUIInput().DispatchMouseMotion(event);
            Draw();
        }

        void ButtonAt(Vec2 at, bool down, uint32_t which = 0) {
            SDL_MouseButtonEvent event = Button(at.x, at.y, down);
            event.which = which;
            if (down) {
                CoreManager::GetUIInput().DispatchMouseButtonDown(event);
            } else {
                CoreManager::GetUIInput().DispatchMouseButtonUp(event);
            }
            Draw();
        }

        /// A turn of the wheel at @p at
        void Wheel(Vec2 at, float dy, float dx = 0.0f) {
            CoreManager::GetUIInput().DispatchMouseWheel(WheelTurn(at.x, at.y, dx, dy));
            Draw();
        }

        /// A mouse pressed at @p from, moved through @p to with the button held and released there
        void DragFromTo(Vec2 from, Vec2 to) {
            MoveTo(from);
            ButtonAt(from, true);
            MoveTo(to, 0, SDL_BUTTON_LMASK);
            ButtonAt(to, false);
        }

        /// A point of the plot at these shares of its width and height, from its top left
        Vec2 InPlot(float shareX, float shareY, const char* name = "Chart") {
            const Rect plot = Chart(name).GetMapping().plot;
            return {plot.x + plot.w * shareX, plot.y + plot.h * shareY};
        }

        UIChartMath::Range RangeX(const char* name = "Chart") {
            return Chart(name).ResolveRanges().x;
        }
        UIChartMath::Range RangeY(const char* name = "Chart") {
            return Chart(name).ResolveRanges().y;
        }

        Vector<Line> Lines(const char* name = "Chart") {
            Vector<Line> found;
            Chart(name).GetReadout().ForEachLine([&found](StringView series, StringView value) { found.push_back({String(series.data(), series.size()), String(value.data(), value.size())}); });
            return found;
        }

        Vector<Vec2> Marks() {
            Vector<Vec2> found;
            Chart().GetReadout().ForEachMark([&found](Vec2 at, const Color&) { found.push_back(at); });
            return found;
        }

        /// The filled rects of the last draw in @p color
        size_t RectsOf(const Color& color) const {
            return static_cast<size_t>(
                std::count_if(_renderer->calls.begin(), _renderer->calls.end(), [&color](const DrawCall& call) { return call.kind == DrawKind::Rect && ColorsEqual(call.color, color); }));
        }

        static double Span(const UIChartMath::Range& range) {
            return range.max - range.min;
        }

        static void ExpectRange(const UIChartMath::Range& actual, const UIChartMath::Range& expected) {
            EXPECT_NEAR(actual.min, expected.min, Span(expected) * 1.0e-4);
            EXPECT_NEAR(actual.max, expected.max, Span(expected) * 1.0e-4);
        }

        static bool ColorsEqual(const Color& a, const Color& b) {
            return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
        }

        static void ExpectAt(Vec2 actual, Vec2 expected) {
            EXPECT_NEAR(actual.x, expected.x, kRectTolerance);
            EXPECT_NEAR(actual.y, expected.y, kRectTolerance);
        }
    };

    TEST_F(UIChartInputTest, AMouseOverThePlotMarksTheNearestPointsAndNamesTheirValues) {
        ASSERT_FALSE(Chart().GetReadout().IsShown());
        const size_t foxesRects = RectsOf(kFoxes);

        // The line is read at the nearest x; of the marks the one at x = 5 is nearer on screen than the one at x = 15
        MoveTo(At(11.0, 2.0));

        EXPECT_EQ(Lines(), (Vector<Line>{{"", "11"}, {"Foxes", "5"}, {"rabbits", "2"}}));
        const Vector<Vec2> marks = Marks();
        ASSERT_EQ(marks.size(), 2u);
        ExpectAt(marks[0], At(10.0, 5.0));
        ExpectAt(marks[1], At(5.0, 2.0));
        EXPECT_GT(RectsOf(kFoxes), foxesRects) << "the mark and the swatch of the plate";
        EXPECT_FALSE(Chart().GetReadout().GetPlate().IsEmpty());
    }

    TEST_F(UIChartInputTest, ThePlateStaysInsideTheElementOnEveryEdgeOfThePlot) {
        const Rect plot = Chart().GetMapping().plot;
        const Rect element = El("Chart").rect;
        for (const Vec2 at : {Vec2{plot.x, plot.y}, Vec2{plot.x + plot.w, plot.y}, Vec2{plot.x, plot.y + plot.h}, Vec2{plot.x + plot.w, plot.y + plot.h}}) {
            MoveTo(at);
            const Rect plate = Chart().GetReadout().GetPlate();
            ASSERT_FALSE(plate.IsEmpty());
            EXPECT_TRUE(RectInside(plate, element));
            EXPECT_TRUE(at.x <= plate.x || at.x >= plate.x + plate.w) << "beside the pointer";
        }
    }

    TEST_F(UIChartInputTest, NothingIsReadOffThePlotOrAfterThePointerLeft) {
        const Rect plot = Chart().GetMapping().plot;
        const Rect element = El("Chart").rect;
        MoveTo(At(11.0, 2.0));
        ASSERT_TRUE(Chart().GetReadout().IsShown());

        MoveTo({element.x + 1.0f, plot.y + plot.h * 0.5f});  // the numbers of the y axis
        EXPECT_FALSE(Chart().GetReadout().IsShown());

        MoveTo(At(11.0, 2.0));
        MoveTo({20.0f, 20.0f});  // over nothing
        EXPECT_FALSE(Chart().GetReadout().IsShown());

        MoveTo(At(11.0, 2.0));
        CoreManager::GetUIInput().EndHover(0);
        Draw();
        EXPECT_FALSE(Chart().GetReadout().IsShown());
    }

    TEST_F(UIChartInputTest, AHiddenOrDisabledScreenAndARecycledItemForgetThePointer) {
        const Vec2 at = At(11.0, 2.0);
        MoveTo(at);
        _canvas->_visible = false;
        Draw();
        _canvas->_visible = true;
        Draw();
        EXPECT_FALSE(Chart().GetReadout().IsShown());

        MoveTo(at);
        _canvas->SetEnabled(false);
        _canvas->SetEnabled(true);
        Draw();
        EXPECT_FALSE(Chart().GetReadout().IsShown());

        MoveTo(at);
        El("Chart").Recycle();
        Draw();
        EXPECT_FALSE(Chart().GetReadout().IsShown());
    }

    TEST_F(UIChartInputTest, AChartWithNoReadoutIsOutOfTheHitTestAndEveryOtherPressGoesWhereItWent) {
        ActionLog actions;
        const Vec2 inPlot = At(11.0, 2.0);
        const Vec2 beside{150.0f, 470.0f};
        const auto click = [this](Vec2 at) {
            ButtonAt(at, true);
            ButtonAt(at, false);
        };

        click(inPlot);
        click(beside);
        EXPECT_EQ(actions.Count("under"), 0u) << "the chart takes the pointer";
        EXPECT_EQ(actions.Count("beside"), 1u);

        Chart().readout = false;
        MoveTo(inPlot);
        EXPECT_FALSE(Chart().GetReadout().IsShown());
        click(inPlot);
        EXPECT_EQ(actions.Count("under"), 1u);
    }

    TEST_F(UIChartInputTest, AFingerShowsItWhileItIsHeld) {
        const Vec2 at = At(11.0, 2.0);
        // The order of a finger: a motion, then the press; the lift releases and ends the hover
        MoveTo(at, kFinger);
        ButtonAt(at, true, kFinger);
        EXPECT_TRUE(Chart().GetReadout().IsShown());
        MoveTo(At(2.0, 2.0), kFinger, SDL_BUTTON_LMASK);
        EXPECT_EQ(Lines(), (Vector<Line>{{"", "2"}, {"Foxes", "1"}, {"rabbits", "2"}}));

        ButtonAt(At(2.0, 2.0), false, kFinger);
        CoreManager::GetUIInput().EndHover(kFinger);
        Draw();
        EXPECT_FALSE(Chart().GetReadout().IsShown());
    }

    TEST_F(UIChartInputTest, ADragThatAScrollViewTakesHidesIt) {
        const Vec2 at = At(10.0, 3.0, "Small");
        MoveTo(at, kFinger);
        ButtonAt(at, true, kFinger);
        ASSERT_TRUE(Chart("Small").GetReadout().IsShown());

        MoveTo({at.x, at.y - 40.0f}, kFinger, SDL_BUTTON_LMASK);
        EXPECT_FALSE(Chart("Small").GetReadout().IsShown());
    }

    TEST_F(UIChartInputTest, NewDataMovesItUnderAStillPointer) {
        MoveTo(At(11.0, 2.0));
        ASSERT_EQ(Marks().size(), 2u);

        Add("foxes"_intern, 11.0, 2.0);
        Draw();
        ASSERT_EQ(Marks().size(), 2u);
        ExpectAt(Marks()[0], At(11.0, 2.0));
        EXPECT_EQ(Lines()[1], (Line{"Foxes", "2"}));

        CoreManager::GetUIChartData().Clear();
        Draw();
        EXPECT_FALSE(Chart().GetReadout().IsShown()) << "no point to read";
    }

    // The allocations are counted only in a build with ENGINE_PROFILER_ALLOC (the profile presets)
    TEST_F(UIChartInputTest, ASteadyFrameWithAReadoutBuildsAndAllocatesNothing) {
        constexpr int kWarmUpFrames = 4;
        constexpr int kMeasuredFrames = 20;
        MoveTo(At(11.0, 2.0));
        const auto draw = [this] {
            _renderer->ClearCalls();
            _manager->DrawAll();
            FrameArena::Advance();
        };
        for (int frame = 0; frame < kWarmUpFrames; ++frame) {
            draw();
        }
        const uint32_t builds = Chart().GetBuildCount();

        ExpectNoAllocations([&] {
            for (int frame = 0; frame < kMeasuredFrames; ++frame) {
                draw();
            }
        });
        EXPECT_EQ(Chart().GetBuildCount(), builds);
    }

    TEST_F(UIChartInputTest, TheWheelZoomsTheNamedAxesAboutThePointer) {
        Chart().zoom = UIChartZoom::X;
        Draw();
        const UIChartMath::Range x = RangeX();
        const UIChartMath::Range y = RangeY();
        const Vec2 at = InPlot(0.25f, 0.5f);
        const double under = Chart().GetMapping().XAt(at.x);

        Wheel(at, 1.0f);

        EXPECT_NEAR(Span(RangeX()), Span(x) * UIChartComponent::kZoomPerNotch, 1.0e-6);
        EXPECT_NEAR(Chart().GetMapping().XAt(at.x), under, Span(x) * 0.01);
        ExpectRange(RangeY(), y);
        ExpectRange(Chart().GetMapping().x, RangeX());
        EXPECT_TRUE(Chart().IsViewMoved());

        Wheel(at, -1.0f);
        EXPECT_FALSE(Chart().IsViewMoved()) << "zoomed out to the whole data";
        ExpectRange(RangeX(), x);
    }

    TEST_F(UIChartInputTest, TheWheelGoesPastAChartWithNoZoomAndPastItsLabels) {
        const UIChartMath::Range x = RangeX();
        Wheel(InPlot(0.5f, 0.5f), 1.0f);
        EXPECT_FALSE(Chart().IsViewMoved());

        Chart().zoom = UIChartZoom::Both;
        Draw();
        Wheel({El("Chart").rect.x + 1.0f, InPlot(0.5f, 0.5f).y}, 1.0f);
        EXPECT_FALSE(Chart().IsViewMoved());
        ExpectRange(RangeX(), x);
    }

    TEST_F(UIChartInputTest, ADragPansTheNamedAxesOnlyAndAShakeMovesNothing) {
        Chart().zoom = UIChartZoom::X;
        Draw();
        const UIChartMath::Range x = RangeX();
        const UIChartMath::Range y = RangeY();
        const Vec2 from = InPlot(0.5f, 0.5f);

        DragFromTo(from, {from.x + UIScrollGesture::kSlop, from.y - 100.0f});
        EXPECT_FALSE(Chart().IsViewMoved()) << "not past the slop along x";

        const float width = Chart().GetMapping().plot.w;
        DragFromTo(from, {from.x + width * 0.25f + UIScrollGesture::kSlop, from.y - 100.0f});
        ExpectRange(RangeX(), {x.min - Span(x) * 0.25, x.max - Span(x) * 0.25});
        ExpectRange(RangeY(), y);

        Chart().zoom = UIChartZoom::Y;
        Draw();
        ExpectRange(RangeX(), x);
        const float height = Chart().GetMapping().plot.h;
        const Vec2 start = InPlot(0.5f, 0.5f);
        DragFromTo(start, {start.x + 100.0f, start.y + height * 0.25f + UIScrollGesture::kSlop});
        ExpectRange(RangeX(), x);
        ExpectRange(RangeY(), {y.min + Span(y) * 0.25, y.max + Span(y) * 0.25});
    }

    TEST_F(UIChartInputTest, AMovedViewStaysWhilePointsArriveAndTheMarkResetsIt) {
        Chart().zoom = UIChartZoom::Both;
        Draw();
        ASSERT_TRUE(Chart().GetResetMark().IsEmpty());
        Wheel(InPlot(0.5f, 0.5f), 2.0f);
        const UIChartMath::Range x = RangeX();
        const UIChartMath::Range y = RangeY();

        Add("foxes"_intern, 100.0, 50.0);
        Draw();
        ExpectRange(RangeX(), x);
        ExpectRange(RangeY(), y);

        const Rect mark = Chart().GetResetMark();
        ASSERT_FALSE(mark.IsEmpty());
        EXPECT_TRUE(RectInside(mark, Chart().GetMapping().plot));
        const Vec2 centre{mark.x + mark.w * 0.5f, mark.y + mark.h * 0.5f};
        MoveTo(centre, kFinger);
        ButtonAt(centre, true, kFinger);
        EXPECT_FALSE(Chart().IsViewMoved());
        EXPECT_EQ(RangeX().max, 100.0);
        EXPECT_TRUE(Chart().GetResetMark().IsEmpty());
        // The press was the mark's: the finger that goes on moves no view
        MoveTo(InPlot(0.2f, 0.8f), kFinger, SDL_BUTTON_LMASK);
        EXPECT_FALSE(Chart().IsViewMoved());
    }

    TEST_F(UIChartInputTest, AnAxisZoomNoLongerNamesOrThatHasNoDataFollowsAgain) {
        Chart().zoom = UIChartZoom::Both;
        Draw();
        const UIChartMath::Range x = RangeX();
        Wheel(InPlot(0.5f, 0.5f), 2.0f);
        const UIChartMath::Range y = RangeY();

        Chart().zoom = UIChartZoom::Y;
        ExpectRange(RangeX(), x);
        Draw();
        ExpectRange(RangeY(), y);

        CoreManager::GetUIChartData().Clear();
        Draw();
        EXPECT_FALSE(Chart().IsViewMoved());

        Add("foxes"_intern, 0.0, 1.0);
        Add("foxes"_intern, 4.0, 2.0);
        Draw();
        Wheel(InPlot(0.5f, 0.5f), 2.0f);
        ASSERT_TRUE(Chart().IsViewMoved());
        El("Chart").Recycle();
        Draw();
        EXPECT_FALSE(Chart().IsViewMoved());
    }

    TEST_F(UIChartInputTest, AChartInAScrollViewTakesTheWheelAndOnlyItsOwnDrags) {
        UIScrollView& page = Get<UIScrollView>("Page");

        // With no zoom the page takes the turn
        Wheel(InPlot(0.5f, 0.5f, "Small"), -1.0f);
        EXPECT_TRUE(page.GetMotion().IsMoving());
        EXPECT_FALSE(Chart("Small").IsViewMoved());
        page.ResetScroll();
        Draw();

        Chart("Small").zoom = UIChartZoom::X;
        Draw();
        Wheel(InPlot(0.5f, 0.5f, "Small"), 1.0f);
        EXPECT_TRUE(Chart("Small").IsViewMoved());
        EXPECT_EQ(page.GetOffset(), 0.0f);
        EXPECT_FALSE(page.GetMotion().IsMoving());
        const UIChartMath::Range zoomed = RangeX("Small");

        const Vec2 from = InPlot(0.5f, 0.8f, "Small");
        DragFromTo(from, {from.x + 2.0f, from.y - 60.0f});
        EXPECT_GT(page.GetOffset(), 0.0f) << "a vertical drag scrolls the page";
        ExpectRange(RangeX("Small"), zoomed);
        page.ResetScroll();
        Draw();

        DragFromTo(InPlot(0.5f, 0.5f, "Small"), InPlot(0.8f, 0.6f, "Small"));
        EXPECT_EQ(page.GetOffset(), 0.0f) << "a horizontal drag is the chart's";
        EXPECT_LT(RangeX("Small").min, zoomed.min);
    }

    TEST_F(UIChartInputTest, AZoomableChartIsCleanOnTheScreenMatrix) {
        ASSERT_NO_FATAL_FAILURE(LoadScene(kAdaptiveXml));
        Draw();
        const auto failures = ValidateOnMatrix(_canvas->GetLayout());
        EXPECT_TRUE(failures.empty()) << DescribeMatrixFailures(failures).c_str();
    }

    // The allocations are counted only in a build with ENGINE_PROFILER_ALLOC (the profile presets)
    TEST_F(UIChartInputTest, ZoomingAFullSeriesAllocatesNothingOnceItsBuffersGrew) {
        constexpr size_t kLimit = 300;
        constexpr int kNotches = 4;
        UIChartData& data = CoreManager::GetUIChartData();
        ASSERT_EQ(data.SetLimit("foxes"_intern, kLimit), UIChartResult::Ok);
        for (size_t i = 0; i < kLimit; ++i) {
            Add("foxes"_intern, static_cast<double>(i), static_cast<double>(i % 7));
        }
        Chart().zoom = UIChartZoom::Both;
        Draw();
        const Vec2 at = InPlot(0.4f, 0.4f);
        const auto zoomInAndOut = [this, at] {
            for (const float turn : {1.0f, -1.0f}) {
                for (int notch = 0; notch < kNotches; ++notch) {
                    CoreManager::GetUIInput().DispatchMouseWheel(WheelTurn(at.x, at.y, 0.0f, turn));
                    _renderer->ClearCalls();
                    _manager->DrawAll();
                    FrameArena::Advance();
                }
            }
        };
        zoomInAndOut();
        zoomInAndOut();

        ExpectNoAllocations(zoomInAndOut);
    }

}  // namespace BECore::Tests
