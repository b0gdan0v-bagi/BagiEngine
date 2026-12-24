#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    struct UIChartPoint {
        double x = 0.0;
        double y = 0.0;
    };

    /// The points of a series, oldest first, as its ring holds them: the run `older`, then the run `newer`. A view: any write to the store ends it
    struct UIChartPoints {
        Span<const UIChartPoint> older;
        Span<const UIChartPoint> newer;

        [[nodiscard]] size_t size() const {
            return older.size() + newer.size();
        }

        [[nodiscard]] bool empty() const {
            return older.empty() && newer.empty();
        }

        [[nodiscard]] const UIChartPoint& operator[](size_t index) const {
            return index < older.size() ? older[index] : newer[index - older.size()];
        }
    };

    /// The part of the data plane a grid covers
    struct UIChartArea {
        double x0 = 0.0;
        double x1 = 0.0;
        double y0 = 0.0;
        double y1 = 0.0;

        [[nodiscard]] bool operator==(const UIChartArea&) const = default;
    };

    /// A grid of values as the store holds it. A view: a new size of the grid or Clear() of the store ends it
    struct UIChartGrid {
        uint32_t columns = 0;  ///< 0, like `rows`: there is no grid
        uint32_t rows = 0;
        UIChartArea area;
        Span<const float> cells;  ///< row by row from the bottom, each from the left; NaN for a cell never set
    };

    CORE_ENUM(UIChartResult, uint8_t, Ok, TooManySeries, TooManyGrids, NotFinite, OutOfRange, EmptyArea, NoGrid, OutsideGrid)

    /**
     * @brief The named series of points and grids of values that charts draw: game code adds points and sets cells, a chart that shows the name follows them.
     *
     * The same way round as `UIVars`: game code writes `CoreManager::GetUIChartData().Add("foxes"_intern, time, count)`, a widget reads at its draw and keeps no data.
     * The number of series and grids, the points of a series and the cells of a grid are bounded, since a script fills the store outside the memory cap of its VM; a series at its
     * limit drops its oldest point for each new one. A refused call stores nothing and makes neither. Grid names are apart from series names. Data only: not saved, no scene, main
     * thread only.
     *
     * Versions tell a reader what to rebuild. The store's grows with every change of any series or grid and never goes back, also not after Clear(). A series takes the store's
     * version at each change of its points, a grid at each change of its size, area or cells, so a version other than 0 names one content; a name without one, or with a series that
     * never got a point, reads 0.
     *
     * A series that reached its limit adds without allocating, a cell is set without allocating, and clearing keeps the buffers for the next series or grid.
     */
    class UIChartData {
    public:
        static constexpr size_t kMaxSeries = 64;
        static constexpr size_t kMaxPoints = 32768;
        static constexpr size_t kMaxGrids = 8;
        static constexpr uint32_t kMaxGridSide = 4096;  ///< columns, or rows
        static constexpr size_t kMaxGridCells = 65536;
        /// The largest magnitude of a coordinate: the difference of two of them stays exact enough for a range
        static constexpr double kMaxMagnitude = 1.0e15;

        /// What Add() says of the coordinates, whatever the series: a caller asks before it interns a name for a point
        [[nodiscard]] static UIChartResult CheckPoint(double x, double y);

        /// What MakeGrid() says of the size and the area, whatever the grid: a caller asks before it interns a name for one
        [[nodiscard]] static UIChartResult CheckGrid(uint32_t columns, uint32_t rows, const Optional<UIChartArea>& area);

        /// What SetCell() says of the value, whatever the cell
        [[nodiscard]] static UIChartResult CheckValue(double value);

        /// Appends a point to the series @p name, which is made when there is none
        UIChartResult Add(PoolString name, double x, double y);

        /// Keeps the newest @p limit points of the series, now and from now on; the series is made when there is none. 0 and more than kMaxPoints are OutOfRange
        UIChartResult SetLimit(PoolString name, size_t limit);

        /// Makes the grid @p name, or resizes it: another size unsets every cell, the same one keeps them. No @p area: a unit per cell from the origin, `[0, columns] x [0, rows]`
        UIChartResult MakeGrid(PoolString name, uint32_t columns, uint32_t rows, const Optional<UIChartArea>& area = {});

        /// Sets the cell of a grid that was made, counted from 0 at the bottom left; kept as a float
        UIChartResult SetCell(PoolString name, uint32_t column, uint32_t row, double value);

        /// Drops the points of the series of that name and unsets the cells of the grid of that name; both stay, the series with its limit, the grid with its size
        /// @return false when there is neither
        bool Clear(PoolString name);

        /// Drops every series with its limit and every grid (the end of a Play, and tests between cases)
        void Clear();

        [[nodiscard]] bool Has(PoolString name) const;

        /// Empty when there is no such series
        [[nodiscard]] UIChartPoints Read(PoolString name) const;

        [[nodiscard]] uint64_t GetSeriesVersion(PoolString name) const;

        /// No columns when there is no such grid
        [[nodiscard]] UIChartGrid ReadGrid(PoolString name) const;

        [[nodiscard]] uint64_t GetGridVersion(PoolString name) const;

        [[nodiscard]] uint64_t GetVersion() const {
            return _version;
        }

    private:
        struct Series {
            PoolString name;
            Vector<UIChartPoint> points;  ///< a ring once it holds `limit` points, else in order with `head` 0
            size_t head = 0;              ///< the oldest point
            size_t limit = kMaxPoints;
            uint64_t version = 0;
            bool live = false;  ///< a dead slot is kept for its buffer
        };

        struct Grid {
            PoolString name;
            Vector<float> cells;
            UIChartArea area;
            uint32_t columns = 0;
            uint32_t rows = 0;
            uint64_t version = 0;
            bool anySet = false;  ///< some cell holds a value
            bool live = false;    ///< a dead slot is kept for its buffer
        };

        [[nodiscard]] Series* Find(PoolString name);
        [[nodiscard]] const Series* Find(PoolString name) const;

        /// @return null when kMaxSeries series live
        [[nodiscard]] Series* FindOrMake(PoolString name);

        [[nodiscard]] Grid* FindGrid(PoolString name);
        [[nodiscard]] const Grid* FindGrid(PoolString name) const;

        /// @return null when kMaxGrids grids live
        [[nodiscard]] Grid* FindOrMakeGrid(PoolString name);

        Vector<Series> _series;
        Vector<Grid> _grids;
        uint64_t _version = 0;
    };

}  // namespace BECore
