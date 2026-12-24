#include "UIChartData.h"

#include <EASTL/algorithm.h>
#include <cmath>
#include <limits>

namespace BECore {

    namespace {

        constexpr size_t kFirstCapacity = 16;
        constexpr float kUnsetCell = std::numeric_limits<float>::quiet_NaN();

        /// The entry of @p name among those that live
        template <class TEntry>
        TEntry* FindLive(Vector<TEntry>& entries, PoolString name) {
            for (TEntry& entry : entries) {
                if (entry.live && entry.name == name) {
                    return &entry;
                }
            }
            return nullptr;
        }

        /// The entry of @p name, else a free slot made live under it; null when @p bound entries live
        template <class TEntry>
        TEntry* FindOrMakeLive(Vector<TEntry>& entries, PoolString name, size_t bound) {
            if (TEntry* const found = FindLive(entries, name)) {
                return found;
            }
            // The slot the name had before has the buffer its content fits in
            TEntry* slot = nullptr;
            for (TEntry& entry : entries) {
                if (!entry.live && (slot == nullptr || entry.name == name)) {
                    slot = &entry;
                }
            }
            if (slot == nullptr) {
                if (entries.size() >= bound) {
                    return nullptr;
                }
                slot = &entries.emplace_back();
            }
            slot->name = name;
            slot->live = true;
            return slot;
        }

    }  // namespace

    UIChartResult UIChartData::CheckPoint(double x, double y) {
        if (!std::isfinite(x) || !std::isfinite(y)) {
            return UIChartResult::NotFinite;
        }
        if (std::abs(x) > kMaxMagnitude || std::abs(y) > kMaxMagnitude) {
            return UIChartResult::OutOfRange;
        }
        return UIChartResult::Ok;
    }

    UIChartResult UIChartData::CheckGrid(uint32_t columns, uint32_t rows, const Optional<UIChartArea>& area) {
        if (columns == 0 || rows == 0 || columns > kMaxGridSide || rows > kMaxGridSide || size_t{columns} * rows > kMaxGridCells) {
            return UIChartResult::OutOfRange;
        }
        if (!area) {
            return UIChartResult::Ok;
        }
        if (const UIChartResult first = CheckPoint(area->x0, area->y0); first != UIChartResult::Ok) {
            return first;
        }
        if (const UIChartResult second = CheckPoint(area->x1, area->y1); second != UIChartResult::Ok) {
            return second;
        }
        return area->x1 > area->x0 && area->y1 > area->y0 ? UIChartResult::Ok : UIChartResult::EmptyArea;
    }

    UIChartResult UIChartData::CheckValue(double value) {
        return CheckPoint(value, value);
    }

    UIChartResult UIChartData::Add(PoolString name, double x, double y) {
        if (const UIChartResult checked = CheckPoint(x, y); checked != UIChartResult::Ok) {
            return checked;
        }
        Series* const series = FindOrMake(name);
        if (series == nullptr) {
            return UIChartResult::TooManySeries;
        }
        Vector<UIChartPoint>& points = series->points;
        if (points.size() < series->limit) {
            // Grown by hand: the doubling of the vector would hold up to twice the limit
            if (points.size() == points.capacity()) {
                points.reserve(std::min(std::max(points.capacity() * 2, kFirstCapacity), series->limit));
            }
            points.push_back({x, y});
        } else {
            points[series->head] = {x, y};
            series->head = (series->head + 1) % points.size();
        }
        series->version = ++_version;
        return UIChartResult::Ok;
    }

    UIChartResult UIChartData::SetLimit(PoolString name, size_t limit) {
        if (limit == 0 || limit > kMaxPoints) {
            return UIChartResult::OutOfRange;
        }
        Series* const series = FindOrMake(name);
        if (series == nullptr) {
            return UIChartResult::TooManySeries;
        }
        Vector<UIChartPoint>& points = series->points;
        eastl::rotate(points.begin(), points.begin() + series->head, points.end());
        series->head = 0;
        series->limit = limit;
        if (points.size() > limit) {
            points.erase(points.begin(), points.begin() + (points.size() - limit));
            series->version = ++_version;
        }
        return UIChartResult::Ok;
    }

    UIChartResult UIChartData::MakeGrid(PoolString name, uint32_t columns, uint32_t rows, const Optional<UIChartArea>& area) {
        if (const UIChartResult checked = CheckGrid(columns, rows, area); checked != UIChartResult::Ok) {
            return checked;
        }
        Grid* const grid = FindOrMakeGrid(name);
        if (grid == nullptr) {
            return UIChartResult::TooManyGrids;
        }
        const UIChartArea covered = area.value_or(UIChartArea{0.0, static_cast<double>(columns), 0.0, static_cast<double>(rows)});
        if (grid->columns != columns || grid->rows != rows) {
            grid->cells.assign(size_t{columns} * rows, kUnsetCell);
            grid->columns = columns;
            grid->rows = rows;
            grid->anySet = false;
        } else if (grid->area == covered) {
            return UIChartResult::Ok;
        }
        grid->area = covered;
        grid->version = ++_version;
        return UIChartResult::Ok;
    }

    UIChartResult UIChartData::SetCell(PoolString name, uint32_t column, uint32_t row, double value) {
        if (const UIChartResult checked = CheckValue(value); checked != UIChartResult::Ok) {
            return checked;
        }
        Grid* const grid = FindGrid(name);
        if (grid == nullptr) {
            return UIChartResult::NoGrid;
        }
        if (column >= grid->columns || row >= grid->rows) {
            return UIChartResult::OutsideGrid;
        }
        float& cell = grid->cells[size_t{row} * grid->columns + column];
        const float next = static_cast<float>(value);
        if (cell != next) {
            cell = next;
            grid->anySet = true;
            grid->version = ++_version;
        }
        return UIChartResult::Ok;
    }

    bool UIChartData::Clear(PoolString name) {
        Series* const series = Find(name);
        if (series != nullptr && !series->points.empty()) {
            series->points.clear();
            series->head = 0;
            series->version = ++_version;
        }
        Grid* const grid = FindGrid(name);
        if (grid != nullptr && grid->anySet) {
            eastl::fill(grid->cells.begin(), grid->cells.end(), kUnsetCell);
            grid->anySet = false;
            grid->version = ++_version;
        }
        return series != nullptr || grid != nullptr;
    }

    void UIChartData::Clear() {
        for (Series& series : _series) {
            series.points.clear();
            series.head = 0;
            series.limit = kMaxPoints;
            series.version = 0;
            series.live = false;
        }
        for (Grid& grid : _grids) {
            grid.columns = 0;
            grid.rows = 0;
            grid.version = 0;
            grid.live = false;
        }
        ++_version;
    }

    bool UIChartData::Has(PoolString name) const {
        return Find(name) != nullptr;
    }

    UIChartPoints UIChartData::Read(PoolString name) const {
        const Series* const series = Find(name);
        if (series == nullptr) {
            return {};
        }
        const UIChartPoint* const data = series->points.data();
        return {.older = {data + series->head, series->points.size() - series->head}, .newer = {data, series->head}};
    }

    uint64_t UIChartData::GetSeriesVersion(PoolString name) const {
        const Series* const series = Find(name);
        return series == nullptr ? 0 : series->version;
    }

    UIChartGrid UIChartData::ReadGrid(PoolString name) const {
        const Grid* const grid = FindGrid(name);
        if (grid == nullptr) {
            return {};
        }
        return {.columns = grid->columns, .rows = grid->rows, .area = grid->area, .cells = {grid->cells.data(), grid->cells.size()}};
    }

    uint64_t UIChartData::GetGridVersion(PoolString name) const {
        const Grid* const grid = FindGrid(name);
        return grid == nullptr ? 0 : grid->version;
    }

    UIChartData::Series* UIChartData::Find(PoolString name) {
        return FindLive(_series, name);
    }

    const UIChartData::Series* UIChartData::Find(PoolString name) const {
        return const_cast<UIChartData*>(this)->Find(name);
    }

    UIChartData::Series* UIChartData::FindOrMake(PoolString name) {
        return FindOrMakeLive(_series, name, kMaxSeries);
    }

    UIChartData::Grid* UIChartData::FindGrid(PoolString name) {
        return FindLive(_grids, name);
    }

    const UIChartData::Grid* UIChartData::FindGrid(PoolString name) const {
        return const_cast<UIChartData*>(this)->FindGrid(name);
    }

    UIChartData::Grid* UIChartData::FindOrMakeGrid(PoolString name) {
        return FindOrMakeLive(_grids, name, kMaxGrids);
    }

}  // namespace BECore
