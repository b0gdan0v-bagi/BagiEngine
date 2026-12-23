#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/PointerId.h>
#include <BECore/Memory/FrameArena.h>
#include <BECore/UI/UIChartComponent.h>
#include <BECore/UI/UIChartData.h>
#include <Common/AllocCheck.h>
#include <Common/Printers.h>
#include <Common/UIInputEvents.h>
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

    // The allocations are counted only in a build with ENGINE_PROFILER_ALLOC (macos-profile)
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

}  // namespace BECore::Tests
