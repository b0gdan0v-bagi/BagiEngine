#include <BECore/GameManager/CoreManager.h>
#include <BECore/UI/UIChartData.h>
#include <Common/AllocCheck.h>
#include <Common/FrameLoopHarness.h>
#include <Common/Printers.h>
#include <gtest/gtest.h>
#include <limits>

namespace BECore::Tests {

    namespace {

        Vector<double> ValuesOf(const UIChartData& data, PoolString name) {
            const UIChartPoints points = data.Read(name);
            Vector<double> values;
            for (size_t i = 0; i < points.size(); ++i) {
                values.push_back(points[i].y);
            }
            return values;
        }

        /// The cells row by row from the bottom, an unset one as @p unset
        Vector<float> CellsOf(const UIChartData& data, PoolString name, float unset = -1.0f) {
            Vector<float> cells;
            for (const float cell : data.ReadGrid(name).cells) {
                cells.push_back(std::isnan(cell) ? unset : cell);
            }
            return cells;
        }

        void AddRange(UIChartData& data, PoolString name, int first, int last) {
            for (int i = first; i <= last; ++i) {
                ASSERT_EQ(data.Add(name, i, i), UIChartResult::Ok);
            }
        }

    }  // namespace

    TEST(UIChartDataTest, AFullSeriesKeepsItsNewestPointsOldestFirst) {
        UIChartData data;
        const PoolString name = "a"_intern;
        ASSERT_EQ(data.SetLimit(name, 4), UIChartResult::Ok);
        AddRange(data, name, 1, 6);

        EXPECT_EQ(ValuesOf(data, name), (Vector<double>{3, 4, 5, 6}));
    }

    TEST(UIChartDataTest, ALimitThatShrinksDropsTheOldestAndOneThatGrowsKeepsTheRest) {
        UIChartData data;
        const PoolString name = "a"_intern;
        ASSERT_EQ(data.SetLimit(name, 4), UIChartResult::Ok);
        AddRange(data, name, 1, 6);  // the ring has wrapped

        ASSERT_EQ(data.SetLimit(name, 3), UIChartResult::Ok);
        EXPECT_EQ(ValuesOf(data, name), (Vector<double>{4, 5, 6}));
        AddRange(data, name, 7, 7);
        EXPECT_EQ(ValuesOf(data, name), (Vector<double>{5, 6, 7}));

        ASSERT_EQ(data.SetLimit(name, 5), UIChartResult::Ok);
        AddRange(data, name, 8, 10);
        EXPECT_EQ(ValuesOf(data, name), (Vector<double>{6, 7, 8, 9, 10}));
    }

    TEST(UIChartDataTest, ARefusedCallStoresNothing) {
        UIChartData data;
        const PoolString name = "a"_intern;
        constexpr double kNan = std::numeric_limits<double>::quiet_NaN();
        constexpr double kInfinity = std::numeric_limits<double>::infinity();

        EXPECT_EQ(data.Add(name, kNan, 0.0), UIChartResult::NotFinite);
        EXPECT_EQ(data.Add(name, 0.0, -kInfinity), UIChartResult::NotFinite);
        EXPECT_EQ(data.Add(name, 2.0 * UIChartData::kMaxMagnitude, 0.0), UIChartResult::OutOfRange);
        EXPECT_EQ(data.Add(name, 0.0, -2.0 * UIChartData::kMaxMagnitude), UIChartResult::OutOfRange);
        EXPECT_EQ(data.SetLimit(name, 0), UIChartResult::OutOfRange);
        EXPECT_EQ(data.SetLimit(name, UIChartData::kMaxPoints + 1), UIChartResult::OutOfRange);

        EXPECT_FALSE(data.Has(name));
        EXPECT_EQ(data.GetVersion(), 0u);
    }

    TEST(UIChartDataTest, TheSeriesPastTheBoundIsRefusedUntilAllAreCleared) {
        UIChartData data;
        for (size_t i = 0; i < UIChartData::kMaxSeries; ++i) {
            ASSERT_EQ(data.Add(PoolString::Intern("series{}"_format(i)), 0.0, 0.0), UIChartResult::Ok);
        }
        const PoolString extra = "extra"_intern;
        EXPECT_EQ(data.Add(extra, 0.0, 0.0), UIChartResult::TooManySeries);
        EXPECT_EQ(data.SetLimit(extra, 1), UIChartResult::TooManySeries);
        EXPECT_FALSE(data.Has(extra));

        EXPECT_TRUE(data.Clear("series0"_intern));
        EXPECT_EQ(data.Add(extra, 0.0, 0.0), UIChartResult::TooManySeries) << "a cleared series still exists";

        data.Clear();
        EXPECT_EQ(data.Add(extra, 0.0, 0.0), UIChartResult::Ok);
    }

    TEST(UIChartDataTest, ClearingOneSeriesKeepsItsLimitAndClearingAllDropsIt) {
        UIChartData data;
        const PoolString name = "a"_intern;
        ASSERT_EQ(data.SetLimit(name, 2), UIChartResult::Ok);
        AddRange(data, name, 1, 3);

        EXPECT_TRUE(data.Clear(name));
        EXPECT_TRUE(data.Read(name).empty());
        AddRange(data, name, 4, 6);
        EXPECT_EQ(ValuesOf(data, name), (Vector<double>{5, 6}));

        data.Clear();
        EXPECT_FALSE(data.Has(name));
        EXPECT_FALSE(data.Clear(name));
        AddRange(data, name, 1, 3);
        EXPECT_EQ(ValuesOf(data, name), (Vector<double>{1, 2, 3}));
    }

    TEST(UIChartDataTest, AVersionMovesWithItsOwnPointsAndNeverGoesBack) {
        UIChartData data;
        const PoolString shown = "shown"_intern;
        const PoolString other = "other"_intern;
        EXPECT_EQ(data.GetSeriesVersion(shown), 0u);
        ASSERT_EQ(data.Add(shown, 0.0, 0.0), UIChartResult::Ok);
        const uint64_t first = data.GetSeriesVersion(shown);
        const uint64_t store = data.GetVersion();
        EXPECT_NE(first, 0u);

        ASSERT_EQ(data.Add(other, 0.0, 0.0), UIChartResult::Ok);
        EXPECT_EQ(data.GetSeriesVersion(shown), first);
        EXPECT_GT(data.GetVersion(), store);

        ASSERT_TRUE(data.Clear(shown));
        const uint64_t cleared = data.GetSeriesVersion(shown);
        EXPECT_GT(cleared, first);

        const uint64_t before = data.GetVersion();
        data.Clear();
        EXPECT_GT(data.GetVersion(), before);
        EXPECT_EQ(data.GetSeriesVersion(shown), 0u);

        ASSERT_EQ(data.Add(shown, 0.0, 0.0), UIChartResult::Ok);
        EXPECT_GT(data.GetSeriesVersion(shown), cleared) << "a reader must not take the new content for the one it saw";
    }

    TEST(UIChartDataTest, AFullSeriesAndARefilledOneAddWithoutAllocating) {
        UIChartData data;
        const PoolString name = "a"_intern;
        constexpr int kLimit = 100;
        ASSERT_EQ(data.SetLimit(name, kLimit), UIChartResult::Ok);
        AddRange(data, name, 1, kLimit);

        ExpectNoAllocations([&] {
            AddRange(data, name, 1, 2 * kLimit);
            data.Clear(name);
            AddRange(data, name, 1, kLimit);
            data.Clear();
            AddRange(data, name, 1, kLimit);
        });
    }

    TEST(UIChartDataTest, AGridKeepsItsCellsForTheSameSizeAndUnsetsThemForAnother) {
        UIChartData data;
        const PoolString name = "a"_intern;
        ASSERT_EQ(data.MakeGrid(name, 3, 2), UIChartResult::Ok);
        EXPECT_EQ(data.ReadGrid(name).area, (UIChartArea{0.0, 3.0, 0.0, 2.0}));
        EXPECT_EQ(CellsOf(data, name), Vector<float>(6, -1.0f));
        ASSERT_EQ(data.SetCell(name, 2, 1, 7.0), UIChartResult::Ok);
        ASSERT_EQ(data.SetCell(name, 1, 0, 4.0), UIChartResult::Ok);
        EXPECT_EQ(CellsOf(data, name), (Vector<float>{-1, 4, -1, -1, -1, 7}));

        const UIChartArea area{-1.0, 1.0, 10.0, 20.0};
        ASSERT_EQ(data.MakeGrid(name, 3, 2, area), UIChartResult::Ok);
        EXPECT_EQ(data.ReadGrid(name).area, area);
        EXPECT_EQ(CellsOf(data, name), (Vector<float>{-1, 4, -1, -1, -1, 7}));

        ASSERT_EQ(data.MakeGrid(name, 2, 3, area), UIChartResult::Ok) << "as many cells, another shape";
        EXPECT_EQ(data.ReadGrid(name).columns, 2u);
        EXPECT_EQ(data.ReadGrid(name).rows, 3u);
        EXPECT_EQ(CellsOf(data, name), Vector<float>(6, -1.0f));
    }

    TEST(UIChartDataTest, ARefusedGridOrCellStoresNothing) {
        UIChartData data;
        const PoolString name = "a"_intern;
        constexpr double kNan = std::numeric_limits<double>::quiet_NaN();
        constexpr uint32_t kSide = UIChartData::kMaxGridSide;
        const uint32_t tallest = static_cast<uint32_t>(UIChartData::kMaxGridCells / kSide);

        EXPECT_EQ(data.MakeGrid(name, 0, 1), UIChartResult::OutOfRange);
        EXPECT_EQ(data.MakeGrid(name, 1, 0), UIChartResult::OutOfRange);
        EXPECT_EQ(data.MakeGrid(name, kSide + 1, 1), UIChartResult::OutOfRange);
        EXPECT_EQ(data.MakeGrid(name, 1, kSide + 1), UIChartResult::OutOfRange);
        EXPECT_EQ(data.MakeGrid(name, kSide, tallest + 1), UIChartResult::OutOfRange);
        EXPECT_EQ(data.MakeGrid(name, 2, 2, UIChartArea{0.0, kNan, 0.0, 1.0}), UIChartResult::NotFinite);
        EXPECT_EQ(data.MakeGrid(name, 2, 2, UIChartArea{0.0, 1.0, -2.0 * UIChartData::kMaxMagnitude, 1.0}), UIChartResult::OutOfRange);
        EXPECT_EQ(data.MakeGrid(name, 2, 2, UIChartArea{1.0, 1.0, 0.0, 1.0}), UIChartResult::EmptyArea);
        EXPECT_EQ(data.MakeGrid(name, 2, 2, UIChartArea{0.0, 1.0, 1.0, 0.0}), UIChartResult::EmptyArea);
        EXPECT_EQ(data.SetCell(name, 0, 0, 1.0), UIChartResult::NoGrid);
        EXPECT_EQ(data.ReadGrid(name).columns, 0u);
        EXPECT_EQ(data.GetVersion(), 0u);

        ASSERT_EQ(data.MakeGrid(name, kSide, tallest), UIChartResult::Ok);
        const uint64_t made = data.GetGridVersion(name);
        EXPECT_EQ(data.SetCell(name, kSide, 0, 1.0), UIChartResult::OutsideGrid);
        EXPECT_EQ(data.SetCell(name, 0, tallest, 1.0), UIChartResult::OutsideGrid);
        EXPECT_EQ(data.SetCell(name, 0, 0, kNan), UIChartResult::NotFinite);
        EXPECT_EQ(data.SetCell(name, 0, 0, 2.0 * UIChartData::kMaxMagnitude), UIChartResult::OutOfRange);
        EXPECT_EQ(data.GetGridVersion(name), made);
    }

    TEST(UIChartDataTest, TheGridPastTheBoundIsRefusedUntilAllAreCleared) {
        UIChartData data;
        for (size_t i = 0; i < UIChartData::kMaxGrids; ++i) {
            ASSERT_EQ(data.MakeGrid(PoolString::Intern("grid{}"_format(i)), 1, 1), UIChartResult::Ok);
        }
        const PoolString extra = "extra"_intern;
        EXPECT_EQ(data.MakeGrid(extra, 1, 1), UIChartResult::TooManyGrids);
        EXPECT_EQ(data.Add(extra, 0.0, 0.0), UIChartResult::Ok) << "grids take no series";

        data.Clear();
        EXPECT_EQ(data.ReadGrid("grid0"_intern).columns, 0u);
        EXPECT_EQ(data.MakeGrid(extra, 1, 1), UIChartResult::Ok);
    }

    TEST(UIChartDataTest, AGridsVersionMovesWithWhatItHoldsOnly) {
        UIChartData data;
        const PoolString name = "a"_intern;
        EXPECT_EQ(data.GetGridVersion(name), 0u);
        ASSERT_EQ(data.MakeGrid(name, 2, 2), UIChartResult::Ok);
        uint64_t last = data.GetGridVersion(name);
        const auto moved = [&] {
            const uint64_t version = data.GetGridVersion(name);
            const bool newer = version > last && version == data.GetVersion();
            last = version;
            return newer;
        };

        ASSERT_EQ(data.SetCell(name, 0, 0, 1.0), UIChartResult::Ok);
        EXPECT_TRUE(moved());
        ASSERT_EQ(data.SetCell(name, 0, 0, 1.0), UIChartResult::Ok);
        ASSERT_EQ(data.MakeGrid(name, 2, 2), UIChartResult::Ok);
        ASSERT_EQ(data.Add(name, 1.0, 1.0), UIChartResult::Ok) << "the series of the same name is another thing";
        EXPECT_EQ(data.GetGridVersion(name), last);
        ASSERT_EQ(data.MakeGrid(name, 2, 2, UIChartArea{0.0, 1.0, 0.0, 1.0}), UIChartResult::Ok);
        EXPECT_TRUE(moved()) << "another area";

        const uint64_t series = data.GetSeriesVersion(name);
        EXPECT_TRUE(data.Clear(name));
        EXPECT_TRUE(moved());
        EXPECT_GT(data.GetSeriesVersion(name), series);
        EXPECT_EQ(CellsOf(data, name), Vector<float>(4, -1.0f));
        EXPECT_EQ(data.ReadGrid(name).columns, 2u);
        EXPECT_TRUE(data.Clear(name)) << "an empty grid is still there";
        EXPECT_EQ(data.GetGridVersion(name), last);
    }

    TEST(UIChartDataTest, CellsAreSetAndAGridRefilledWithoutAllocating) {
        UIChartData data;
        const PoolString name = "a"_intern;
        constexpr uint32_t kSide = 16;
        ASSERT_EQ(data.MakeGrid(name, kSide, kSide), UIChartResult::Ok);

        ExpectNoAllocations([&] {
            for (uint32_t i = 0; i < kSide * kSide; ++i) {
                data.SetCell(name, i % kSide, i / kSide, i);
            }
            data.Clear(name);
            data.MakeGrid(name, kSide, kSide / 2);
            data.Clear();
            data.MakeGrid(name, kSide, kSide);
            data.SetCell(name, 0, 0, 1.0);
        });
    }

    TEST(UIChartDataTest, ANewPointAsksForOneMoreFrame) {
        EngineEnvironment::EnsureCoreServices();
        CoreManager::GetUIChartData().Clear();
        {
            FrameLoopHarness loop;
            ASSERT_TRUE(loop.Settle());
            CoreManager& core = CoreManager::GetInstance();

            core.BeginDemandedFrame(loop.Now());
            ASSERT_EQ(CoreManager::GetUIChartData().Add("frame_test"_intern, 0.0, 1.0), UIChartResult::Ok);
            core.EndDemandedFrame();
            EXPECT_EQ(loop.Step(), FramePlanKind::Frame);
        }
        CoreManager::GetUIChartData().Clear();
    }

}  // namespace BECore::Tests
