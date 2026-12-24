// `bagi.charts` of a script (LuauHost/LuauBinding): the named series that a chart component draws

#include <BECore/Format/Format.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/ReaderLimits.h>
#include <BECore/Scripting/ScriptHost.h>
#include <BECore/UI/UIChartData.h>
#include <BECore/UI/UIVars.h>
#include <Common/AllocCheck.h>
#include <Common/FreshText.h>
#include <Common/Printers.h>
#include <LuauHost/LuauVm.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        /// `refused(code, call)` asserts that the call raises the error of that code
        constexpr StringView kRefused = "local function refused(code, call) local ok, message = pcall(call) assert(not ok, 'accepted') assert(string.find(message, code, 1, true), message) end\n";

        class LuauChartsTest : public ::testing::Test {
        protected:
            void SetUp() override {
                CoreManager::GetUIChartData().Clear();
            }

            void TearDown() override {
                CoreManager::GetUIChartData().Clear();
                CoreManager::GetUIVars().Clear();
            }

            void Run(StringView source) {
                const auto result = _vm.Run("charts", source);
                EXPECT_TRUE(result.has_value()) << result.error().c_str();
            }

            /// The series of a name that a script interned; empty for a name nobody did
            static UIChartPoints PointsOf(StringView name) {
                const Optional<PoolString> series = PoolString::Find(name);
                return series ? CoreManager::GetUIChartData().Read(*series) : UIChartPoints{};
            }

            static UIChartGrid GridOf(StringView name) {
                const Optional<PoolString> grid = PoolString::Find(name);
                return grid ? CoreManager::GetUIChartData().ReadGrid(*grid) : UIChartGrid{};
            }

            ControlRoots _roots;
            ScriptHost _host{_roots};
            LuauVm _vm{_host};
        };

    }  // namespace

    TEST_F(LuauChartsTest, ALimitSetBeforeTheFirstPointOfANewNameHolds) {
        const String name = FreshText("script_series");

        Run(Format(R"(
            bagi.charts.limit("{0}", 2)
            for i = 1, 3 do bagi.charts.add("{0}", i, i * 10) end
        )",
                   name));

        const UIChartPoints points = PointsOf(StringView(name));
        ASSERT_EQ(points.size(), 2u);
        EXPECT_EQ(points[0].x, 2.0);
        EXPECT_EQ(points[1].y, 30.0);
    }

    TEST_F(LuauChartsTest, ClearOfOneSeriesKeepsItsLimitAndClearOfAllDropsIt) {
        Run(R"(
            bagi.charts.limit("foxes", 1)
            bagi.charts.add("foxes", 1, 1)
            bagi.charts.add("rabbits", 1, 1)
            bagi.charts.clear("foxes")
        )");
        EXPECT_TRUE(PointsOf("foxes").empty());
        EXPECT_EQ(PointsOf("rabbits").size(), 1u);

        Run(R"(bagi.charts.add("foxes", 2, 2) bagi.charts.add("foxes", 3, 3))");
        EXPECT_EQ(PointsOf("foxes").size(), 1u);

        Run(R"(
            bagi.charts.clear()
            bagi.charts.add("foxes", 4, 4)
            bagi.charts.add("foxes", 5, 5)
        )");
        EXPECT_EQ(PointsOf("foxes").size(), 2u);
        EXPECT_TRUE(PointsOf("rabbits").empty());
    }

    TEST_F(LuauChartsTest, ARefusedCallStoresNothingAndNeitherItNorAClearInterns) {
        const String unknown = FreshText("script_series");
        const uint64_t version = CoreManager::GetUIChartData().GetVersion();

        Run(Format(R"({0}
            local name = "{1}"
            bagi.charts.clear(name)
            refused("bad_arguments", function() bagi.charts.add("", 1, 1) end)
            refused("bad_arguments", function() bagi.charts.add(7, 1, 1) end)
            refused("bad_arguments", function() bagi.charts.add(name, 1) end)
            refused("bad_arguments", function() bagi.charts.add(name, "1", 1) end)
            refused("bad_arguments", function() bagi.charts.add(name, 0 / 0, 1) end)
            refused("bad_arguments", function() bagi.charts.add(name, 1, math.huge) end)
            refused("limit_exceeded", function() bagi.charts.add(name, 1, {2} * 2) end)
            refused("limit_exceeded", function() bagi.charts.add(name .. string.rep("n", {3}), 1, 1) end)
            refused("bad_arguments", function() bagi.charts.limit(name) end)
            refused("bad_arguments", function() bagi.charts.limit("", 5) end)
            refused("bad_arguments", function() bagi.charts.limit(name, 0) end)
            refused("bad_arguments", function() bagi.charts.limit(name, 1.5) end)
            refused("bad_arguments", function() bagi.charts.limit(name, math.huge) end)
            refused("limit_exceeded", function() bagi.charts.limit(name, {4} + 1) end)
            refused("bad_arguments", function() bagi.charts.clear("") end)
            refused("bad_arguments", function() bagi.charts.clear(7) end)
        )",
                   kRefused, unknown, UIChartData::kMaxMagnitude, ReaderLimits::kMaxPoolStringBytes, UIChartData::kMaxPoints));

        EXPECT_EQ(CoreManager::GetUIChartData().GetVersion(), version);
        EXPECT_FALSE(PoolString::Find(StringView(unknown)).has_value());
    }

    TEST_F(LuauChartsTest, AFullStoreRefusesANewSeriesAndStillFeedsTheOldOnes) {
        Run(Format(R"({0}
            for i = 1, {1} do bagi.charts.add("series" .. i, i, i) end
            refused("limit_exceeded", function() bagi.charts.add("one more", 1, 1) end)
            refused("limit_exceeded", function() bagi.charts.limit("one more", 5) end)
            bagi.charts.add("series1", 2, 2)
        )",
                   kRefused, UIChartData::kMaxSeries));

        EXPECT_EQ(PointsOf("series1").size(), 2u);
    }

    TEST_F(LuauChartsTest, NewSeriesNamesSpendTheBudgetOfNewVariableNames) {
        // Long names, so that few of them spend the budget
        Run(Format(R"({0}
            local stem = "{1}" .. string.rep("n", 4000)
            bagi.charts.add("known", 1, 1)
            local spent = false
            for i = 1, {2} // 4000 + 1 do
                if not pcall(bagi.vars.set, stem .. i, 1) then spent = true break end
            end
            assert(spent, "the budget was not spent")
            local fresh = stem .. "series"
            refused("limit_exceeded", function() bagi.charts.add(fresh, 1, 1) end)
            refused("limit_exceeded", function() bagi.charts.limit(fresh, 5) end)
            bagi.charts.add("known", 2, 2)
            bagi.charts.add(stem .. 1, 1, 1)
        )",
                   kRefused, FreshText("script_series_budget"), ScriptHost::kMaxInternedBytes));

        EXPECT_EQ(PointsOf("known").size(), 2u);
    }

    TEST_F(LuauChartsTest, AGridIsMadeAndItsCellsAreCountedFromOne) {
        const String name = FreshText("script_grid");

        Run(Format(R"(
            bagi.charts.grid("{0}", 3, 2)
            bagi.charts.cell("{0}", 1, 1, 5)
            bagi.charts.cell("{0}", 3, 2, -2.5)
        )",
                   name));
        const UIChartGrid grid = GridOf(StringView(name));
        ASSERT_EQ(grid.cells.size(), 6u);
        EXPECT_EQ(grid.cells[0], 5.0f);
        EXPECT_EQ(grid.cells[5], -2.5f);
        EXPECT_EQ(grid.area, (UIChartArea{0.0, 3.0, 0.0, 2.0}));

        Run(Format(R"(bagi.charts.grid("{0}", 3, 2, -1, 1, 0, 100))", name));
        EXPECT_EQ(GridOf(StringView(name)).area, (UIChartArea{-1.0, 1.0, 0.0, 100.0}));
        EXPECT_EQ(GridOf(StringView(name)).cells[0], 5.0f);

        Run(Format(R"(bagi.charts.clear("{0}"))", name));
        EXPECT_TRUE(std::isnan(GridOf(StringView(name)).cells[0]));
    }

    TEST_F(LuauChartsTest, ARefusedGridOrCellStoresNothingAndInternsNoName) {
        const String unknown = FreshText("script_grid");
        Run(R"(bagi.charts.grid("made", 2, 2))");
        const uint64_t version = CoreManager::GetUIChartData().GetVersion();

        Run(Format(R"({0}
            local name = "{1}"
            refused("bad_arguments", function() bagi.charts.grid("", 2, 2) end)
            refused("bad_arguments", function() bagi.charts.grid(name, 2) end)
            refused("bad_arguments", function() bagi.charts.grid(name, 0, 2) end)
            refused("bad_arguments", function() bagi.charts.grid(name, 2, 1.5) end)
            refused("bad_arguments", function() bagi.charts.grid(name, "2", 2) end)
            refused("bad_arguments", function() bagi.charts.grid(name, 2, 2, 0, 1) end)
            refused("bad_arguments", function() bagi.charts.grid(name, 2, 2, 0, 1, 0, "1") end)
            refused("bad_arguments", function() bagi.charts.grid(name, 2, 2, 0, 0 / 0, 0, 1) end)
            refused("bad_arguments", function() bagi.charts.grid(name, 2, 2, 1, 1, 0, 1) end)
            refused("limit_exceeded", function() bagi.charts.grid(name, 2, 2, 0, {2} * 2, 0, 1) end)
            refused("limit_exceeded", function() bagi.charts.grid(name, {3} + 1, 1) end)
            refused("limit_exceeded", function() bagi.charts.grid(name, 1e30, 1) end)
            refused("limit_exceeded", function() bagi.charts.grid(name, {3}, {3}) end)
            refused("limit_exceeded", function() bagi.charts.grid(name .. string.rep("n", {4}), 1, 1) end)
            refused("not_found", function() bagi.charts.cell(name, 1, 1, 1) end)
            refused("bad_arguments", function() bagi.charts.cell("made", 1, 1) end)
            refused("bad_arguments", function() bagi.charts.cell("made", 1.5, 1, 1) end)
            refused("bad_arguments", function() bagi.charts.cell("made", 1, 1, 0 / 0) end)
            refused("limit_exceeded", function() bagi.charts.cell("made", 1, 1, {2} * 2) end)
            refused("out_of_range", function() bagi.charts.cell("made", 0, 1, 1) end)
            refused("out_of_range", function() bagi.charts.cell("made", 3, 1, 1) end)
            refused("out_of_range", function() bagi.charts.cell("made", 1, 3, 1) end)
            refused("out_of_range", function() bagi.charts.cell("made", 1, 1e30, 1) end)
        )",
                   kRefused, unknown, UIChartData::kMaxMagnitude, UIChartData::kMaxGridSide, ReaderLimits::kMaxPoolStringBytes));

        EXPECT_EQ(CoreManager::GetUIChartData().GetVersion(), version);
        EXPECT_FALSE(PoolString::Find(StringView(unknown)).has_value());
    }

    TEST_F(LuauChartsTest, AFullStoreRefusesANewGridAndStillFeedsTheOldOnes) {
        Run(Format(R"({0}
            for i = 1, {1} do bagi.charts.grid("grid" .. i, 2, 2) end
            refused("limit_exceeded", function() bagi.charts.grid("one more grid", 2, 2) end)
            bagi.charts.cell("grid1", 1, 1, 3)
        )",
                   kRefused, UIChartData::kMaxGrids));

        EXPECT_EQ(GridOf("grid1").cells[0], 3.0f);
    }

    TEST_F(LuauChartsTest, ASetOfACellAllocatesNothing) {
        ASSERT_TRUE(_vm.Run("warm", R"(
            bagi.charts.grid("heat", 8, 8)
            local n = 0
            function step()
                n += 1
                bagi.charts.cell("heat", n % 8 + 1, n % 3 + 1, n)
            end
        )")
                        .has_value());
        const auto step = [this] { EXPECT_TRUE(_vm.CallGlobal("step").has_value()); };
        step();
        step();
        _vm.SetGarbageCollection(false);
        const LuauMemoryStats before = _vm.GetMemoryStats();

        ExpectNoAllocations([&step] {
            for (int i = 0; i < 16; ++i) {
                step();
            }
        });

        const LuauMemoryStats after = _vm.GetMemoryStats();
        _vm.SetGarbageCollection(true);
        EXPECT_EQ(after.allocations, before.allocations);
        EXPECT_EQ(after.heapBytes, before.heapBytes);
    }

    TEST_F(LuauChartsTest, AnAddToAFullSeriesAllocatesNothing) {
        ASSERT_TRUE(_vm.Run("warm", R"(
            bagi.charts.limit("foxes", 8)
            local time = 0
            function step()
                time += 1
                bagi.charts.add("foxes", time, time % 3)
            end
            for i = 1, 8 do step() end
        )")
                        .has_value());
        const auto step = [this] { EXPECT_TRUE(_vm.CallGlobal("step").has_value()); };
        step();
        step();
        _vm.SetGarbageCollection(false);
        const LuauMemoryStats before = _vm.GetMemoryStats();

        ExpectNoAllocations([&step] {
            for (int i = 0; i < 16; ++i) {
                step();
            }
        });

        const LuauMemoryStats after = _vm.GetMemoryStats();
        _vm.SetGarbageCollection(true);
        EXPECT_EQ(after.allocations, before.allocations);
        EXPECT_EQ(after.heapBytes, before.heapBytes);
    }

}  // namespace BECore::Tests
