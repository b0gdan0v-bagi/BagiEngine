#include <BECore/GameManager/CoreManager.h>
#include <BECore/Memory/FrameArena.h>
#include <BECore/UI/UIChartComponent.h>
#include <BECore/UI/UIChartData.h>
#include <BECore/UI/UIThemes.h>
#include <Common/AllocCheck.h>
#include <Common/UITestSupport.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kChartXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Hud" layer="10"><components>
      <component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize">
        <elements>
          <element type="UIElement" name="Chart" x="100" y="100" width="400" height="300">
            <components>
              <component type="UIChartComponent">
                <series>
                  <item data="foxes" color="200,10,10,255"/>
                  <item data="rabbits" color="10,200,10,255" mode="Points"/>
                </series>
              </component>
            </components>
          </element>
        </elements>
      </component>
    </components></node>
  </nodes></scene>
</scenes></SceneManager>)";

        constexpr Color kFoxes{200, 10, 10, 255};
        constexpr Color kRabbits{10, 200, 10, 255};
        /// How far the ink of a line or a mark of the default width may reach past the place of its point
        constexpr float kInk = 4.0f;

        struct PlacedText {
            UIChartTextRole role;
            String text;
            Rect area;
        };

        bool SameHue(const Color& a, const Color& b) {
            return a.r == b.r && a.g == b.g && a.b == b.b;
        }

    }  // namespace

    class UIChartComponentTest : public UISceneFixture {
    protected:
        void SetUp() override {
            UISceneFixture::SetUp();
            ASSERT_NO_FATAL_FAILURE(LoadScene(kChartXml));
            ASSERT_TRUE(_canvas);
        }

        UIChartComponent& Chart() {
            return ComponentOf<UIChartComponent>("Chart");
        }

        static void Add(PoolString name, double x, double y) {
            ASSERT_EQ(CoreManager::GetUIChartData().Add(name, x, y), UIChartResult::Ok);
        }

        static void AddSamples() {
            Add("foxes"_intern, 0.0, 1.0);
            Add("foxes"_intern, 10.0, 5.0);
            Add("foxes"_intern, 20.0, 3.0);
            Add("rabbits"_intern, 5.0, 2.0);
            Add("rabbits"_intern, 15.0, 4.0);
        }

        /// The vertices of the last draw in the hue of @p color, whatever their alpha
        Vector<Vec2> VerticesOf(const Color& color) const {
            Vector<Vec2> found;
            for (const DrawCall& call : _renderer->calls) {
                for (const GeometryVertex& vertex : call.vertices) {
                    if (SameHue(vertex.color, color)) {
                        found.push_back({vertex.x, vertex.y});
                    }
                }
            }
            return found;
        }

        size_t RectCount() const {
            return static_cast<size_t>(std::count_if(_renderer->calls.begin(), _renderer->calls.end(), [](const DrawCall& call) { return call.kind == DrawKind::Rect; }));
        }

        Vector<PlacedText> Texts() {
            Vector<PlacedText> found;
            Chart().ForEachText([&found](UIChartTextRole role, StringView text, const Rect& area) { found.push_back({role, String(text.data(), text.size()), area}); });
            return found;
        }

        Vector<String> TextsOf(UIChartTextRole role) {
            Vector<String> found;
            for (const PlacedText& shown : Texts()) {
                if (shown.role == role) {
                    found.push_back(shown.text);
                }
            }
            return found;
        }

        /// No text lies on another, out of the element or in the plot
        void ExpectTextsApart() {
            const Vector<PlacedText> texts = Texts();
            const Rect& element = El("Chart").rect;
            const Rect& plot = Chart().GetMapping().plot;
            const auto overlap = [](const Rect& a, const Rect& b) {
                return a.x + kRectTolerance < b.x + b.w && b.x + kRectTolerance < a.x + a.w && a.y + kRectTolerance < b.y + b.h && b.y + kRectTolerance < a.y + a.h;
            };
            for (size_t i = 0; i < texts.size(); ++i) {
                EXPECT_TRUE(RectInside(texts[i].area, element)) << texts[i].text.c_str();
                EXPECT_FALSE(overlap(texts[i].area, plot)) << texts[i].text.c_str() << " lies in the plot";
                for (size_t j = i + 1; j < texts.size(); ++j) {
                    EXPECT_FALSE(overlap(texts[i].area, texts[j].area)) << texts[i].text.c_str() << " / " << texts[j].text.c_str();
                }
            }
        }

        void ExpectInPlot(const Vector<Vec2>& vertices) {
            const Rect& plot = Chart().GetMapping().plot;
            for (const Vec2& vertex : vertices) {
                EXPECT_GE(vertex.x, plot.x - kInk);
                EXPECT_LE(vertex.x, plot.x + plot.w + kInk);
                EXPECT_GE(vertex.y, plot.y - kInk);
                EXPECT_LE(vertex.y, plot.y + plot.h + kInk);
            }
        }
    };

    TEST_F(UIChartComponentTest, TheSeriesAreDrawnInTheirColoursOverTheGridAndTheAxes) {
        AddSamples();
        Draw();

        EXPECT_GT(RectCount(), 2u) << "grid lines besides the two axes";
        EXPECT_FALSE(VerticesOf(kFoxes).empty());
        EXPECT_EQ(VerticesOf(kRabbits).size(), 8u) << "a quad for each of the two points";
        ExpectInPlot(VerticesOf(kFoxes));
        ExpectInPlot(VerticesOf(kRabbits));
        EXPECT_TRUE(RectInside(Chart().GetMapping().plot, El("Chart").rect));
    }

    TEST_F(UIChartComponentTest, ANewPointShowsAtTheNextDrawAndAnUnchangedStoreBuildsNothing) {
        AddSamples();
        Draw();
        const size_t before = VerticesOf(kFoxes).size();
        ASSERT_EQ(Chart().GetBuildCount(), 1u);

        Draw();
        Add("wolves"_intern, 1.0, 1.0);  // a series the chart does not show
        Draw();
        EXPECT_EQ(Chart().GetBuildCount(), 1u);
        EXPECT_EQ(VerticesOf(kFoxes).size(), before);

        Add("foxes"_intern, 30.0, 4.0);
        Draw();
        EXPECT_EQ(Chart().GetBuildCount(), 2u);
        EXPECT_GT(VerticesOf(kFoxes).size(), before);

        CoreManager::GetUIChartData().Clear();
        Draw();
        EXPECT_EQ(Chart().GetBuildCount(), 3u);
        EXPECT_TRUE(VerticesOf(kFoxes).empty());
    }

    TEST_F(UIChartComponentTest, AFieldWriteShowsAtTheNextDrawWithNoInvalidate) {
        AddSamples();
        Draw();

        constexpr Color kBlue{10, 10, 200, 255};
        Chart().series[0].color = kBlue;
        Draw();
        EXPECT_TRUE(VerticesOf(kFoxes).empty());
        EXPECT_FALSE(VerticesOf(kBlue).empty());

        Chart().yMax = 100.0;
        Draw();
        EXPECT_EQ(Chart().GetMapping().y.max, 100.0);
        EXPECT_EQ(Chart().ResolveRanges().y.max, 100.0);

        Chart().grid = false;
        Chart().legend = false;
        Draw();
        EXPECT_EQ(RectCount(), 2u) << "the axes";
        EXPECT_EQ(Chart().GetBuildCount(), 4u);
    }

    TEST_F(UIChartComponentTest, WhatLiesOutsideTheFixedEndsIsCut) {
        Chart().xMin = 0.0;
        Chart().xMax = 10.0;
        Chart().yMin = 0.0;
        Chart().yMax = 10.0;
        Add("foxes"_intern, -10.0, 5.0);
        Add("foxes"_intern, 5.0, 5.0);
        Add("foxes"_intern, 6.0, 50.0);
        Add("foxes"_intern, 20.0, 5.0);
        Add("rabbits"_intern, 50.0, 50.0);
        Add("rabbits"_intern, 5.0, 5.0);
        Draw();

        EXPECT_FALSE(VerticesOf(kFoxes).empty());
        ExpectInPlot(VerticesOf(kFoxes));
        EXPECT_EQ(VerticesOf(kRabbits).size(), 4u) << "the mark of the one point inside";
    }

    TEST_F(UIChartComponentTest, ATransparentColourIsTakenFromThePaletteAndAZeroWidthDrawsNothing) {
        AddSamples();
        Chart().series[0].color = UIColor();
        Chart().series[1].width = 0.0f;
        Draw();

        EXPECT_FALSE(VerticesOf(UIChartComponent::GetPaletteColor(0)).empty());
        EXPECT_TRUE(VerticesOf(kRabbits).empty());
    }

    TEST_F(UIChartComponentTest, ANameWithNoSeriesLeavesTheAxesAlone) {
        Draw();

        EXPECT_GE(RectCount(), 2u);
        EXPECT_TRUE(VerticesOf(kFoxes).empty());
        EXPECT_TRUE(VerticesOf(kRabbits).empty());
    }

    TEST_F(UIChartComponentTest, ASeriesColourThatIsATokenFollowsTheTheme) {
        constexpr Color kFirst{1, 2, 3, 255};
        constexpr Color kSecond{4, 5, 6, 255};
        UIThemes& themes = CoreManager::GetUIThemes();
        themes.Set("first"_intern, "chartLine", kFirst);
        themes.Set("second"_intern, "chartLine", kSecond);
        ASSERT_TRUE(themes.SetTheme("first"_intern));
        AddSamples();
        Chart().series[0].color = UIColor::FromToken("chartLine"_intern);
        El("Chart").ResetTheme();
        Draw();
        EXPECT_FALSE(VerticesOf(kFirst).empty());

        ASSERT_TRUE(themes.SetTheme("second"_intern));
        Draw();
        EXPECT_FALSE(VerticesOf(kSecond).empty());
        EXPECT_TRUE(VerticesOf(kFirst).empty());
    }

    TEST_F(UIChartComponentTest, TheNumbersOfTheAxesFollowARangeThatGrew) {
        AddSamples();
        Draw();
        const Vector<String> before = TextsOf(UIChartTextRole::XTick);
        ASSERT_FALSE(before.empty());
        ASSERT_FALSE(TextsOf(UIChartTextRole::YTick).empty());
        EXPECT_EQ(before.back(), "20");

        Add("foxes"_intern, 2000.0, 1.0);
        Draw();
        const Vector<String> after = TextsOf(UIChartTextRole::XTick);
        ASSERT_FALSE(after.empty());
        EXPECT_EQ(after.back(), "2000");
        ExpectTextsApart();
    }

    TEST_F(UIChartComponentTest, TheLegendNamesEverySeriesAndTheTitlesFollowTheVariables) {
        CoreManager::GetUIVars().Set("unit"_intern, "days");
        Chart().series[0].label = "Foxes ({unit})";
        Chart().xTitle = "Time in {unit}";
        Chart().yTitle = "Heads";
        AddSamples();
        Draw();

        EXPECT_EQ(TextsOf(UIChartTextRole::Legend), (Vector<String>{"Foxes (days)", "rabbits"}));
        EXPECT_EQ(TextsOf(UIChartTextRole::XTitle), (Vector<String>{"Time in days"}));
        EXPECT_EQ(TextsOf(UIChartTextRole::YTitle), (Vector<String>{"Heads"}));
        ExpectTextsApart();

        CoreManager::GetUIVars().Set("unit"_intern, "years");
        Draw();
        EXPECT_EQ(TextsOf(UIChartTextRole::Legend), (Vector<String>{"Foxes (years)", "rabbits"}));
        EXPECT_EQ(TextsOf(UIChartTextRole::XTitle), (Vector<String>{"Time in years"}));
    }

    TEST_F(UIChartComponentTest, ASmallChartDropsWhatHasNoRoomAndNeverOverlapsTexts) {
        Chart().xTitle = "A long title of the horizontal axis";
        Chart().yTitle = "A long title of the vertical axis";
        AddSamples();
        Add("foxes"_intern, 123456.0, 98765.0);
        Draw();
        const size_t atFullSize = Texts().size();

        UIElement& element = El("Chart");
        for (const Vec2 size : {Vec2{300.0f, 150.0f}, Vec2{160.0f, 100.0f}, Vec2{100.0f, 60.0f}, Vec2{40.0f, 30.0f}, Vec2{4.0f, 2.0f}}) {
            SCOPED_TRACE(Format("{} x {}", size.x, size.y).c_str());
            element.style.rect.width = UILength::Px(size.x);
            element.style.rect.height = UILength::Px(size.y);
            _canvas->Invalidate();
            Draw();
            ExpectTextsApart();
            EXPECT_LT(Texts().size(), atFullSize);
        }
        EXPECT_TRUE(Texts().empty()) << "nothing fits in a few units";
    }

    TEST_F(UIChartComponentTest, ASteadyFrameAndAFrameThatAppendsToAFullSeriesAllocateNothing) {
        constexpr size_t kLineLimit = 150;
        constexpr size_t kMarkLimit = 60;
        constexpr int kWarmUpFrames = 60;  // past the first time the x axis shows its most numbers: a number never shown before is laid out once
        constexpr int kMeasuredFrames = 40;
        constexpr int kShape = 7;  // the values repeat, so the range of y stays
        UIChartData& data = CoreManager::GetUIChartData();
        ASSERT_EQ(data.SetLimit("foxes"_intern, kLineLimit), UIChartResult::Ok);
        ASSERT_EQ(data.SetLimit("rabbits"_intern, kMarkLimit), UIChartResult::Ok);
        CoreManager::GetUIVars().Set("steadyUnit"_intern, "days");
        Chart().xTitle = "Time in {steadyUnit}";
        Chart().series[0].label = "Foxes";
        int time = 0;
        const auto append = [&] {
            Add("foxes"_intern, time, time % kShape);
            Add("rabbits"_intern, time, (time + 3) % kShape);
            ++time;
        };
        const auto draw = [&] {
            _renderer->ClearCalls();
            _manager->DrawAll();
            FrameArena::Advance();
        };
        for (size_t i = 0; i < kLineLimit; ++i) {
            append();
        }
        Draw();
        for (int frame = 0; frame < kWarmUpFrames; ++frame) {
            append();
            draw();
        }

        ExpectNoAllocations([&] {
            for (int frame = 0; frame < kMeasuredFrames; ++frame) {
                draw();  // steady
                append();
                draw();
            }
        });
    }

    TEST_F(UIChartComponentTest, WithoutAxesOnlyTheSeriesAreDrawnAndThePlotKeepsTheReachOfTheWidestInk) {
        AddSamples();
        Chart().axes = false;
        Chart().legend = false;
        Chart().xTitle = "Days";
        Chart().yTitle = "Animals";
        Draw();

        // The marks of the rabbits reach farther than half the line of the foxes
        const float reach = Chart().series[1].width * UIChartComponent::kMarkWidths * 0.5f;
        const Rect element = El("Chart").rect;
        ExpectRect(Chart().GetMapping().plot, {element.x + reach, element.y + reach, element.w - 2.0f * reach, element.h - 2.0f * reach});

        EXPECT_TRUE(Texts().empty());
        ASSERT_EQ(_renderer->calls.size(), 1u);
        EXPECT_EQ(_renderer->calls[0].kind, DrawKind::Geometry);
        for (const GeometryVertex& vertex : _renderer->calls[0].vertices) {
            EXPECT_TRUE(SameHue(vertex.color, kFoxes) || SameHue(vertex.color, kRabbits));
        }
        for (const Color& color : {kFoxes, kRabbits}) {
            EXPECT_FALSE(VerticesOf(color).empty());
        }
    }

    TEST_F(UIChartComponentTest, WithoutAxesTheMiddleOfAFixedRangeIsTheMiddleOfTheElement) {
        Add("foxes"_intern, 0.0, 0.0);
        Add("foxes"_intern, 10.0, 0.0);
        Chart().series.pop_back();
        Chart().axes = false;
        Chart().legend = false;
        Chart().yMin = -5.0;
        Chart().yMax = 5.0;
        Draw();

        const Rect element = El("Chart").rect;
        const float middle = element.y + element.h * 0.5f;
        const float reach = (Chart().series[0].width + 1.0f) * 0.5f;  // the line and its ramp of an output pixel
        const UIChartMath::Mapping& mapping = Chart().GetMapping();
        EXPECT_NEAR(mapping.Y(0.0), middle, kRectTolerance);
        EXPECT_NEAR(mapping.X(0.0), element.x + reach, kRectTolerance);
        EXPECT_NEAR(mapping.X(10.0), element.x + element.w - reach, kRectTolerance);
        const Vector<Vec2> line = VerticesOf(kFoxes);
        ASSERT_FALSE(line.empty());
        for (const Vec2& vertex : line) {
            EXPECT_NEAR(vertex.y, middle, reach + kRectTolerance);
            EXPECT_GE(vertex.x, element.x - kRectTolerance);
            EXPECT_LE(vertex.x, element.x + element.w + kRectTolerance);
        }
    }

    TEST_F(UIChartComponentTest, TurningTheAxesBackOnDrawsWhatWasDrawnBefore) {
        AddSamples();
        Draw();
        const size_t rects = RectCount();
        const size_t texts = Texts().size();
        const Rect plot = Chart().GetMapping().plot;

        Chart().axes = false;
        Draw();
        // The legend is its own field: it keeps its names and their room above the plot
        const Vector<PlacedText> names = Texts();
        ASSERT_EQ(names.size(), 2u);
        for (const PlacedText& name : names) {
            EXPECT_EQ(name.role, UIChartTextRole::Legend);
            EXPECT_LE(name.area.y + name.area.h, Chart().GetMapping().plot.y + kRectTolerance);
        }

        Chart().axes = true;
        Draw();
        EXPECT_EQ(RectCount(), rects);
        EXPECT_EQ(Texts().size(), texts);
        ExpectRect(Chart().GetMapping().plot, plot);
    }

}  // namespace BECore::Tests
