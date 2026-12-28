// The members of LuauBinding behind `bagi.vars` and `bagi.charts`, whose new names share one budget of the pool
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/MethodCall.h>
#include <BECore/Reflection/ReaderLimits.h>
#include <BECore/UI/UIChartData.h>
#include <BECore/UI/UITextEdit.h>
#include <BECore/UI/UIVars.h>
#include <LuauHost/LuauBinding.h>
#include <LuauHost/LuauCall.h>
#include <LuauHost/LuauLimits.h>
#include <cmath>
#include <lua.h>

namespace BECore {

    namespace {

        using LuauCall::PushError;
        using LuauCall::ToText;

        int PushNameRefused(lua_State* state, int raise, StringView what) {
            return PushError(
                state, raise, ScriptStatus::limit_exceeded,
                Format("a new {} name is at most {} bytes, and the new names of one scene at most {} bytes in all", what, ReaderLimits::kMaxPoolStringBytes, ScriptHost::kMaxInternedBytes));
        }

        /// The store of the chart data refuses a new series only when it is full
        int PushTooManySeries(lua_State* state, int raise) {
            return PushError(state, raise, ScriptStatus::limit_exceeded, Format("there are at most {} chart series", UIChartData::kMaxSeries));
        }

        /// The number in the slot when it is one with no fraction
        Optional<double> ToWholeNumber(lua_State* state, int index) {
            if (lua_type(state, index) != LUA_TNUMBER) {
                return std::nullopt;
            }
            const double number = lua_tonumber(state, index);
            return std::isfinite(number) && number == std::floor(number) ? Optional<double>(number) : std::nullopt;
        }

    }  // namespace

    int LuauBinding::VarsGet(lua_State* state) {
        const Optional<StringView> name = ToText(state, 1);
        if (!name || name->empty()) {
            return PushError(state, kRaise, ScriptStatus::bad_arguments, "bagi.vars.get takes the name of a variable and, if wanted, a default");
        }
        const UIVars& variables = CoreManager::GetUIVars();
        // Found, never interned: a read must not grow the pool
        const Optional<PoolString> known = PoolString::Find(*name);
        if (known && variables.Has(*known)) {
            const StringView value = variables.Get(*known);
            lua_pushlstring(state, value.data(), value.size());
        } else if (lua_gettop(state) >= 2) {
            lua_pushvalue(state, 2);
        } else {
            lua_pushnil(state);
        }
        return 1;
    }

    int LuauBinding::VarsSet(lua_State* state) {
        const Optional<StringView> name = ToText(state, 1);
        const int type = lua_type(state, 2);
        if (!name || name->empty() || (type != LUA_TSTRING && type != LUA_TNUMBER && type != LUA_TBOOLEAN && type != LUA_TNIL)) {
            return PushError(state, kRaise, ScriptStatus::bad_arguments, "bagi.vars.set takes the name of a variable and a text, a number, a boolean or nil");
        }
        UIVars& variables = CoreManager::GetUIVars();
        if (type == LUA_TNIL) {
            if (const Optional<PoolString> known = PoolString::Find(*name)) {
                variables.Remove(*known);
            }
            return 0;
        }
        const Optional<StringView> text = ToText(state, 2);
        if (text && text->size() > UITextEdit::kMaxBytes) {
            return PushError(state, kRaise, ScriptStatus::limit_exceeded, Format("a variable holds a text of at most {} bytes", UITextEdit::kMaxBytes));
        }
        // Before the name is interned, so that a refused write leaves nothing
        const size_t limit = _guard.GetLimits().variables;
        if (limit != 0 && variables.GetCount() >= limit) {
            if (const Optional<PoolString> known = PoolString::Find(*name); !known || !variables.Has(*known)) {
                return PushError(state, kRaise, ScriptStatus::limit_exceeded, Format("there are at most {} variables: remove one with nil", limit));
            }
        }
        const Optional<PoolString> variable = InternUnderBudget(*name);
        if (!variable) {
            return PushNameRefused(state, kRaise, "variable");
        }
        if (text) {
            variables.Set(*variable, *text);
        } else if (type == LUA_TBOOLEAN) {
            variables.Set(*variable, lua_toboolean(state, 2) != 0);
        } else {
            variables.Set(*variable, lua_tonumber(state, 2));
        }
        return 0;
    }

    int LuauBinding::ChartsAdd(lua_State* state) {
        const Optional<StringView> name = ToText(state, 1);
        if (!name || name->empty() || lua_type(state, 2) != LUA_TNUMBER || lua_type(state, 3) != LUA_TNUMBER) {
            return PushError(state, kRaise, ScriptStatus::bad_arguments, "bagi.charts.add takes the name of a series and two numbers, x and y");
        }
        const double x = lua_tonumber(state, 2);
        const double y = lua_tonumber(state, 3);
        // Before the name: a refused point must not grow the pool
        const UIChartResult checked = UIChartData::CheckPoint(x, y);
        if (checked == UIChartResult::NotFinite) {
            return PushError(state, kRaise, ScriptStatus::bad_arguments, "bagi.charts.add takes finite numbers only");
        }
        if (checked != UIChartResult::Ok) {
            return PushError(state, kRaise, ScriptStatus::limit_exceeded, Format("a coordinate of a chart is at most {} in magnitude", UIChartData::kMaxMagnitude));
        }
        const Optional<PoolString> series = InternUnderBudget(*name);
        if (!series) {
            return PushNameRefused(state, kRaise, "series");
        }
        if (CoreManager::GetUIChartData().Add(*series, x, y) != UIChartResult::Ok) {
            return PushTooManySeries(state, kRaise);
        }
        return 0;
    }

    int LuauBinding::ChartsLimit(lua_State* state) {
        const Optional<StringView> name = ToText(state, 1);
        const double points = lua_type(state, 2) == LUA_TNUMBER ? lua_tonumber(state, 2) : 0.0;
        if (!name || name->empty() || !std::isfinite(points) || points < 1.0 || points != std::floor(points)) {
            return PushError(state, kRaise, ScriptStatus::bad_arguments, "bagi.charts.limit takes the name of a series and a whole number of points, 1 or more");
        }
        if (points > static_cast<double>(UIChartData::kMaxPoints)) {
            return PushError(state, kRaise, ScriptStatus::limit_exceeded, Format("a series keeps at most {} points", UIChartData::kMaxPoints));
        }
        // A new name is interned as for a point: the limit of a series may come before its first one
        const Optional<PoolString> series = InternUnderBudget(*name);
        if (!series) {
            return PushNameRefused(state, kRaise, "series");
        }
        if (CoreManager::GetUIChartData().SetLimit(*series, static_cast<size_t>(points)) != UIChartResult::Ok) {
            return PushTooManySeries(state, kRaise);
        }
        return 0;
    }

    int LuauBinding::ChartsClear(lua_State* state) {
        if (lua_isnoneornil(state, 1)) {
            CoreManager::GetUIChartData().Clear();
            return 0;
        }
        const Optional<StringView> name = ToText(state, 1);
        if (!name || name->empty()) {
            return PushError(state, kRaise, ScriptStatus::bad_arguments, "bagi.charts.clear takes the name of a series or a grid, or nothing");
        }
        // Found, never interned: a name the pool does not have names nothing
        if (const Optional<PoolString> series = PoolString::Find(*name)) {
            CoreManager::GetUIChartData().Clear(*series);
        }
        return 0;
    }

    int LuauBinding::ChartsGrid(lua_State* state) {
        constexpr int kFirstEnd = 4;
        constexpr int kEnds = 4;
        const Optional<StringView> name = ToText(state, 1);
        const Optional<double> columns = ToWholeNumber(state, 2);
        const Optional<double> rows = ToWholeNumber(state, 3);
        int given = 0;
        double ends[kEnds] = {};
        bool numbers = true;
        for (int i = 0; i < kEnds; ++i) {
            if (lua_isnoneornil(state, kFirstEnd + i)) {
                continue;
            }
            ++given;
            numbers = numbers && lua_type(state, kFirstEnd + i) == LUA_TNUMBER;
            ends[i] = lua_tonumber(state, kFirstEnd + i);
        }
        if (!name || name->empty() || !columns || !rows || *columns < 1.0 || *rows < 1.0 || !numbers || (given != 0 && given != kEnds)) {
            return PushError(state, kRaise, ScriptStatus::bad_arguments,
                             "bagi.charts.grid takes the name of a grid, its columns and rows (whole numbers, 1 or more) and, together or not at all, the numbers x0, x1, y0 and y1");
        }
        const Optional<UIChartArea> area = given == 0 ? Optional<UIChartArea>() : UIChartArea{ends[0], ends[1], ends[2], ends[3]};
        // A side past the bound would not fit the integer it becomes
        const bool sides = *columns <= UIChartData::kMaxGridSide && *rows <= UIChartData::kMaxGridSide;
        // Before the name: a refused grid must not grow the pool
        const UIChartResult checked = sides ? UIChartData::CheckGrid(static_cast<uint32_t>(*columns), static_cast<uint32_t>(*rows), area) : UIChartResult::OutOfRange;
        if (checked == UIChartResult::NotFinite) {
            return PushError(state, kRaise, ScriptStatus::bad_arguments, "bagi.charts.grid takes finite numbers only");
        }
        if (checked == UIChartResult::EmptyArea) {
            return PushError(state, kRaise, ScriptStatus::bad_arguments, "the area of a grid goes from x0 up to a greater x1 and from y0 up to a greater y1");
        }
        if (checked != UIChartResult::Ok) {
            return PushError(state, kRaise, ScriptStatus::limit_exceeded,
                             Format("a grid has at most {} columns or rows and {} cells, and an end of its area is at most {} in magnitude", UIChartData::kMaxGridSide, UIChartData::kMaxGridCells,
                                    UIChartData::kMaxMagnitude));
        }
        const Optional<PoolString> grid = InternUnderBudget(*name);
        if (!grid) {
            return PushNameRefused(state, kRaise, "grid");
        }
        if (CoreManager::GetUIChartData().MakeGrid(*grid, static_cast<uint32_t>(*columns), static_cast<uint32_t>(*rows), area) != UIChartResult::Ok) {
            return PushError(state, kRaise, ScriptStatus::limit_exceeded, Format("there are at most {} chart grids", UIChartData::kMaxGrids));
        }
        return 0;
    }

    int LuauBinding::ChartsCell(lua_State* state) {
        const Optional<StringView> name = ToText(state, 1);
        const Optional<double> column = ToWholeNumber(state, 2);
        const Optional<double> row = ToWholeNumber(state, 3);
        const double value = lua_type(state, 4) == LUA_TNUMBER ? lua_tonumber(state, 4) : 0.0;
        if (!name || name->empty() || !column || !row || lua_type(state, 4) != LUA_TNUMBER || !std::isfinite(value)) {
            return PushError(state, kRaise, ScriptStatus::bad_arguments, "bagi.charts.cell takes the name of a grid, a column and a row (whole numbers from 1) and a finite value");
        }
        if (UIChartData::CheckValue(value) != UIChartResult::Ok) {
            return PushError(state, kRaise, ScriptStatus::limit_exceeded, Format("a value of a grid is at most {} in magnitude", UIChartData::kMaxMagnitude));
        }
        UIChartData& data = CoreManager::GetUIChartData();
        // Found, never interned: a name the pool does not have has no grid
        const Optional<PoolString> grid = PoolString::Find(*name);
        const UIChartGrid shape = grid ? data.ReadGrid(*grid) : UIChartGrid{};
        if (shape.columns == 0) {
            return PushError(state, kRaise, ScriptStatus::not_found, Format("there is no chart grid '{}': bagi.charts.grid makes one", ShownName(*name)));
        }
        if (*column < 1.0 || *column > shape.columns || *row < 1.0 || *row > shape.rows) {
            return PushError(state, kRaise, ScriptStatus::out_of_range, Format("the grid '{}' has {} columns and {} rows, counted from 1", ShownName(*name), shape.columns, shape.rows));
        }
        data.SetCell(*grid, static_cast<uint32_t>(*column) - 1, static_cast<uint32_t>(*row) - 1, value);
        return 0;
    }

    Optional<PoolString> LuauBinding::InternUnderBudget(StringView name) {
        if (const Optional<PoolString> known = PoolString::Find(name)) {
            return known;
        }
        if (name.size() > ReaderLimits::kMaxPoolStringBytes || !_newNames.Take(name)) {
            return std::nullopt;
        }
        return PoolString::Intern(name);
    }

}  // namespace BECore
