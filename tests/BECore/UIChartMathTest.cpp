#include <BECore/UI/UIChartMath.h>
#include <BECore/UI/UIChartView.h>
#include <Common/AllocCheck.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <algorithm>
#include <cmath>
#include <gtest/gtest.h>
#include <limits>

namespace BECore::Tests {

    namespace {

        using namespace UIChartMath;

        constexpr Rect kPlot{10.0f, 20.0f, 100.0f, 50.0f};

        UIChartPoints ViewOf(const Vector<UIChartPoint>& points) {
            return {.older = {points.data(), points.size()}, .newer = {}};
        }

        Extent ExtentOf(const Vector<UIChartPoint>& points) {
            Extent extent;
            extent.Add(ViewOf(points));
            return extent;
        }

        Vector<String> LabelsOf(const Range& range, float axisPixels, float spacingPixels) {
            const Ticks ticks = MakeTicks(range, axisPixels, spacingPixels);
            Vector<String> labels;
            for (uint32_t i = 0; i < ticks.count; ++i) {
                String label;
                FormatTick(ticks, i, label);
                labels.push_back(label);
            }
            return labels;
        }

        Mapping PlotOf(const Range& x, const Range& y) {
            return {.plot = kPlot, .x = x, .y = y};
        }

    }  // namespace

    TEST(UIChartMathTest, WithoutDataTheRangeIsZeroToOne) {
        const Range range = ResolveRange({}, {}, {});
        EXPECT_EQ(range.min, 0.0);
        EXPECT_EQ(range.max, 1.0);
    }

    TEST(UIChartMathTest, TheDataSpanTheRange) {
        const Extent extent = ExtentOf({{3.0, -2.0}, {1.0, 8.0}, {2.0, 0.0}});
        const Range x = ResolveRange(extent.x, {}, {});
        const Range y = ResolveRange(extent.y, {}, {});

        EXPECT_EQ(x.min, 1.0);
        EXPECT_EQ(x.max, 3.0);
        EXPECT_EQ(y.min, -2.0);
        EXPECT_EQ(y.max, 8.0);
    }

    TEST(UIChartMathTest, OnePointAndEqualValuesGetRoomOnBothSides) {
        for (const double value : {0.0, 7.0, -7.0, 1.0e-20, 1.0e-12, UIChartData::kMaxMagnitude}) {
            const Extent extent = ExtentOf({{value, value}, {value, value}});
            const Range range = ResolveRange(extent.y, {}, {});

            EXPECT_TRUE(IsUsable(range)) << value;
            EXPECT_LT(range.min, value);
            EXPECT_GT(range.max, value);
        }
    }

    TEST(UIChartMathTest, AFixedEndStaysAndAReversedPairIsSwapped) {
        const Extent extent = ExtentOf({{0.0, 1.0}, {0.0, 5.0}});

        const Range bottom = ResolveRange(extent.y, 0.0, {});
        EXPECT_EQ(bottom.min, 0.0);
        EXPECT_EQ(bottom.max, 5.0);

        const Range above = ResolveRange(extent.y, 10.0, {});
        EXPECT_EQ(above.min, 10.0) << "the data lie under the fixed end";
        EXPECT_TRUE(IsUsable(above));

        const Range below = ResolveRange(extent.y, {}, -10.0);
        EXPECT_EQ(below.max, -10.0);
        EXPECT_TRUE(IsUsable(below));

        const Range reversed = ResolveRange(extent.y, 20.0, -20.0);
        EXPECT_EQ(reversed.min, -20.0);
        EXPECT_EQ(reversed.max, 20.0);

        EXPECT_TRUE(IsUsable(ResolveRange(extent.y, 4.0, 4.0)));
        EXPECT_TRUE(IsUsable(ResolveRange({}, 1.0e-12, 0.0)));
        EXPECT_TRUE(IsUsable(ResolveRange({}, {}, -1.0e-12)));

        const Range broken = ResolveRange(extent.y, std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity());
        EXPECT_EQ(broken.min, 1.0) << "a non-finite end is none";
        EXPECT_EQ(broken.max, 5.0);
    }

    TEST(UIChartMathTest, TicksAreRoundValuesWithShortLabels) {
        EXPECT_EQ(LabelsOf({0.0, 1.0}, 500.0f, 100.0f), (Vector<String>{"0", "0.2", "0.4", "0.6", "0.8", "1"}));
        EXPECT_EQ(LabelsOf({-0.3, 0.3}, 600.0f, 100.0f), (Vector<String>{"-0.3", "-0.2", "-0.1", "0", "0.1", "0.2", "0.3"}));
        EXPECT_EQ(LabelsOf({-7.0, 93.0}, 400.0f, 80.0f), (Vector<String>{"0", "20", "40", "60", "80"}));
        EXPECT_EQ(LabelsOf({0.0, 1.0e7}, 200.0f, 40.0f), (Vector<String>{"0", "2M", "4M", "6M", "8M", "10M"}));
        EXPECT_EQ(LabelsOf({1000000.0, 1000200.0}, 200.0f, 100.0f), (Vector<String>{"1M", "1.0001M", "1.0002M"}));
    }

    TEST(UIChartMathTest, ALongerAxisGetsMoreTicksUpToABound) {
        const Range range{0.0, 100.0};
        EXPECT_LT(MakeTicks(range, 100.0f, 50.0f).count, MakeTicks(range, 1000.0f, 50.0f).count);
        EXPECT_GE(MakeTicks(range, 1.0f, 50.0f).count, 1u);
        EXPECT_LE(MakeTicks(range, 1.0e9f, 1.0f).count, kMaxTickIntervals + 1);
    }

    TEST(UIChartMathTest, YGrowsUpwardsOnTheScreen) {
        const Mapping map = PlotOf({0.0, 10.0}, {0.0, 10.0});

        EXPECT_FLOAT_EQ(map.X(0.0), kPlot.x);
        EXPECT_FLOAT_EQ(map.X(10.0), kPlot.x + kPlot.w);
        EXPECT_FLOAT_EQ(map.Y(0.0), kPlot.y + kPlot.h);
        EXPECT_FLOAT_EQ(map.Y(10.0), kPlot.y);
    }

    TEST(UIChartMathTest, ASpikeSurvivesTheReduction) {
        Vector<UIChartPoint> points;
        constexpr int kCount = 10000;
        for (int i = 0; i < kCount; ++i) {
            points.push_back({static_cast<double>(i), i == 5003 ? 10.0 : (i == 7001 ? -10.0 : 0.0)});
        }
        const Mapping map = PlotOf({0.0, kCount}, {-10.0, 10.0});
        Vector<Vec2> line;
        ReduceLine(ViewOf(points), map, 1.0f, line);

        const auto [top, bottom] = std::minmax_element(line.begin(), line.end(), [](const Vec2& a, const Vec2& b) { return a.y < b.y; });
        ASSERT_NE(top, line.end());
        EXPECT_FLOAT_EQ(top->y, map.Y(10.0));
        EXPECT_FLOAT_EQ(bottom->y, map.Y(-10.0));
        EXPECT_TRUE(std::is_sorted(line.begin(), line.end(), [](const Vec2& a, const Vec2& b) { return a.x < b.x; })) << "the corners keep the order of the points";
    }

    TEST(UIChartMathTest, AManyPointSeriesCostsAFewCornersAColumn) {
        Vector<UIChartPoint> points;
        constexpr int kCount = 100000;
        for (int i = 0; i < kCount; ++i) {
            points.push_back({static_cast<double>(i), static_cast<double>(i % 17)});
        }
        const Mapping map = PlotOf({0.0, kCount}, {0.0, 16.0});
        Vector<Vec2> line;
        ReduceLine(ViewOf(points), map, 2.0f, line);

        const size_t columns = static_cast<size_t>(kPlot.w * 2.0f);
        EXPECT_GE(line.size(), columns);
        EXPECT_LE(line.size(), 4 * columns);
    }

    TEST(UIChartMathTest, PointsOutsideTheRangeKeepTheLineThatEntersThePlot) {
        const Vector<UIChartPoint> points{{-100.0, 5.0}, {-50.0, 5.0}, {5.0, 5.0}, {60.0, 5.0}, {70.0, 5.0}};
        const Mapping map = PlotOf({0.0, 10.0}, {0.0, 10.0});
        Vector<Vec2> line;
        Vector<Segment> segments;
        ReduceLine(ViewOf(points), map, 1.0f, line);
        ClipLine({line.data(), line.size()}, kPlot, segments);

        ASSERT_FALSE(segments.empty());
        EXPECT_FLOAT_EQ(segments.front().a.x, kPlot.x);
        EXPECT_FLOAT_EQ(Back(segments).b.x, kPlot.x + kPlot.w);
    }

    TEST(UIChartMathTest, ASegmentAcrossThePlotIsCutAtItsEdges) {
        const Vector<Vec2> line{{0.0f, 45.0f}, {200.0f, 45.0f}, {200.0f, 500.0f}};
        Vector<Segment> segments;
        ClipLine({line.data(), line.size()}, kPlot, segments);

        ASSERT_EQ(segments.size(), 1u) << "the second segment lies outside";
        EXPECT_FLOAT_EQ(segments[0].a.x, kPlot.x);
        EXPECT_FLOAT_EQ(segments[0].b.x, kPlot.x + kPlot.w);
        EXPECT_FLOAT_EQ(segments[0].a.y, 45.0f);
    }

    TEST(UIChartMathTest, MarksAreOneAPixelCellAndOnlyInsideThePlot) {
        const Vector<UIChartPoint> points{{5.0, 5.0}, {5.05, 4.95}, {6.0, 5.0}, {20.0, 5.0}, {5.0, -1.0}};
        const Mapping map = PlotOf({0.0, 10.0}, {0.0, 10.0});
        Cells cells;
        Vector<Vec2> marks;
        ReducePoints(ViewOf(points), map, 1.0f, cells, marks);

        ASSERT_EQ(marks.size(), 2u);
        EXPECT_FLOAT_EQ(marks[0].x, map.X(5.0));
        EXPECT_FLOAT_EQ(marks[1].x, map.X(6.0));
    }

    TEST(UIChartMathTest, NonFinitePointsAndHugeValuesGiveFiniteOutput) {
        constexpr double kNan = std::numeric_limits<double>::quiet_NaN();
        constexpr double kInfinity = std::numeric_limits<double>::infinity();
        const Vector<UIChartPoint> points{{0.0, 1.0}, {kNan, 2.0}, {1.0, kInfinity}, {2.0, std::numeric_limits<double>::max()}, {3.0, -std::numeric_limits<double>::max()}, {4.0, 1.0}};
        const Extent extent = ExtentOf(points);
        const Range x = ResolveRange(extent.x, {}, {});
        const Range y = ResolveRange(extent.y, 0.0, 1.0);
        const Mapping map = PlotOf(x, y);
        Vector<Vec2> line;
        Vector<Segment> segments;
        ReduceLine(ViewOf(points), map, std::numeric_limits<float>::quiet_NaN(), line);
        ClipLine({line.data(), line.size()}, kPlot, segments);

        ASSERT_EQ(line.size(), 4u) << "the two points that are no numbers are passed over";
        for (const Vec2& corner : line) {
            EXPECT_TRUE(std::isfinite(corner.x) && std::isfinite(corner.y));
        }
        for (const Segment& segment : segments) {
            for (const Vec2& end : {segment.a, segment.b}) {
                EXPECT_TRUE(end.x >= kPlot.x && end.x <= kPlot.x + kPlot.w && end.y >= kPlot.y && end.y <= kPlot.y + kPlot.h);
            }
        }
    }

    TEST(UIChartMathTest, AnEmptyPlotGivesNothing) {
        const Vector<UIChartPoint> points{{0.0, 0.0}, {1.0, 1.0}};
        Mapping map = PlotOf({0.0, 1.0}, {0.0, 1.0});
        map.plot.w = -5.0f;
        Vector<Vec2> line{{1.0f, 1.0f}};
        Cells cells;
        ReduceLine(ViewOf(points), map, 1.0f, line);
        EXPECT_TRUE(line.empty());
        ReducePoints(ViewOf(points), map, 1.0f, cells, line);
        EXPECT_TRUE(line.empty());
    }

    TEST(UIChartMathTest, FillingGrownBuffersAllocatesNothing) {
        Vector<UIChartPoint> points;
        for (int i = 0; i < 1000; ++i) {
            points.push_back({static_cast<double>(i), static_cast<double>(i % 7)});
        }
        const Mapping map = PlotOf({0.0, 1000.0}, {0.0, 6.0});
        Vector<Vec2> line;
        Vector<Vec2> marks;
        Vector<Segment> segments;
        Cells cells;
        String label;
        const auto build = [&] {
            const Ticks ticks = MakeTicks(map.y, kPlot.h, 20.0f);
            for (uint32_t i = 0; i < ticks.count; ++i) {
                FormatTick(ticks, i, label);
            }
            ReduceLine(ViewOf(points), map, 2.0f, line);
            ClipLine({line.data(), line.size()}, map.plot, segments);
            ReducePoints(ViewOf(points), map, 2.0f, cells, marks);
        };
        build();
        ExpectNoAllocations(build);
    }

    TEST(UIChartMathTest, TheNearestPointIsOneOnThePlotReadByXOrByDistance) {
        // kPlot spans x 10..110 and y 20..70: with ranges of 0..10 a unit of x is 10 wide and a unit of y 5 high
        const Mapping map{kPlot, {0.0, 10.0}, {0.0, 10.0}};
        const Vector<UIChartPoint> points{{2.0, 9.0}, {4.0, 1.0}, {5.0, 50.0}, {std::numeric_limits<double>::quiet_NaN(), 1.0}};
        const Vec2 pointer{map.X(3.9), map.Y(9.0)};

        EXPECT_EQ(FindNearestX(ViewOf(points), map, pointer.x), Optional<size_t>(1u));
        EXPECT_EQ(FindNearest(ViewOf(points), map, pointer), Optional<size_t>(0u));
        EXPECT_EQ(FindNearestX(ViewOf(points), map, map.X(5.0)), Optional<size_t>(1u)) << "the point above the plot is not read";
        EXPECT_FALSE(FindNearest(ViewOf(Vector<UIChartPoint>{{20.0, 1.0}}), map, pointer).has_value());
        EXPECT_NEAR(map.XAt(map.X(3.9)), 3.9, 1.0e-4);
    }

    TEST(UIChartMathTest, AValueBetweenTheTicksKeepsTwoDigitsMoreThanTheStep) {
        const auto format = [](double value, const Range& range) {
            String text;
            FormatValue(value, MakeTicks(range, 400.0f, 100.0f), text);
            return text;
        };

        EXPECT_EQ(format(12.3456, {0.0, 20.0}), "12.35") << "a step of 5";
        EXPECT_EQ(format(12.0, {0.0, 20.0}), "12");
        EXPECT_EQ(format(-0.001, {0.0, 20.0}), "0") << "no sign for nothing";
        EXPECT_EQ(format(1234567.0, {0.0, 2000000.0}), "1.235M") << "a step of 500000";
        EXPECT_EQ(format(1234567.0, {0.0, 20000000.0}), "1.23M");
    }

    TEST(UIChartViewTest, AZoomKeepsTheValueUnderItAndStopsAtBothLimits) {
        constexpr Range kData{0.0, 100.0};
        UIChartView view;

        view.Zoom(UIChartAxis::X, kData, 0.2, 0.5);
        EXPECT_DOUBLE_EQ(view.Show(UIChartAxis::X, kData).min, 10.0);
        EXPECT_DOUBLE_EQ(view.Show(UIChartAxis::X, kData).max, 60.0);
        EXPECT_DOUBLE_EQ(view.Show(UIChartAxis::Y, kData).max, 100.0);

        for (int i = 0; i < 100; ++i) {
            view.Zoom(UIChartAxis::X, kData, 0.5, 0.5);
        }
        const Range deepest = view.Show(UIChartAxis::X, kData);
        EXPECT_GE(deepest.max - deepest.min, 100.0 * UIChartView::kMinSpanShare);
        EXPECT_TRUE(IsUsable(deepest));

        view.Zoom(UIChartAxis::X, kData, 0.5, 1.0e9);
        EXPECT_FALSE(view.IsMoved()) << "the whole data is the data's again";

        const Range narrow{1.0e15, 1.0e15 + 2000.0};
        for (int i = 0; i < 20; ++i) {
            view.Zoom(UIChartAxis::X, narrow, 0.5, 0.5);
        }
        EXPECT_TRUE(IsUsable(view.Show(UIChartAxis::X, narrow)));
    }

    TEST(UIChartViewTest, APanKeepsTheCentreOverTheDataAndAHeldRangeOutlivesGrowth) {
        constexpr Range kData{0.0, 100.0};
        UIChartView view;
        view.Zoom(UIChartAxis::X, kData, 0.5, 0.5);
        const uint32_t revision = view.GetRevision();

        view.Pan(UIChartAxis::X, kData, 50.0);
        EXPECT_DOUBLE_EQ(view.Show(UIChartAxis::X, kData).min, 75.0);
        EXPECT_DOUBLE_EQ(view.Show(UIChartAxis::X, kData).max, 125.0);
        EXPECT_GT(view.GetRevision(), revision);

        view.Pan(UIChartAxis::X, kData, 1.0);  // already at the end: nothing moves
        EXPECT_EQ(view.GetRevision(), revision + 1);
        EXPECT_DOUBLE_EQ(view.Show(UIChartAxis::X, {0.0, 500.0}).max, 125.0);

        view.Pan(UIChartAxis::X, kData, std::numeric_limits<double>::quiet_NaN());
        view.Zoom(UIChartAxis::X, kData, 0.5, std::numeric_limits<double>::infinity());
        EXPECT_EQ(view.GetRevision(), revision + 1);

        view.Reset();
        EXPECT_FALSE(view.IsMoved());
    }

}  // namespace BECore::Tests
