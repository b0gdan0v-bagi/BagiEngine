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

    CORE_ENUM(UIChartResult, uint8_t, Ok, TooManySeries, NotFinite, OutOfRange)

    /**
     * @brief The named series of points that charts draw: game code adds points, a chart that shows the name follows them.
     *
     * The same way round as `UIVars`: game code writes `CoreManager::GetUIChartData().Add("foxes"_intern, time, count)`, a widget reads at its draw and keeps no data.
     * Both the number of series and the points of each are bounded, since a script fills the store outside the memory cap of its VM; a series at its limit drops its
     * oldest point for each new one. A refused call stores nothing and makes no series. Data only: not saved, no scene, main thread only.
     *
     * Versions tell a reader what to rebuild. The store's grows with every change of any series and never goes back, also not after Clear(). A series takes the store's
     * version at each change of its points, so a version other than 0 names one content; a name without a series, or with one that never got a point, reads 0.
     *
     * A series that reached its limit adds without allocating, and clearing keeps the buffers for the next series.
     */
    class UIChartData {
    public:
        static constexpr size_t kMaxSeries = 64;
        static constexpr size_t kMaxPoints = 32768;
        /// The largest magnitude of a coordinate: the difference of two of them stays exact enough for a range
        static constexpr double kMaxMagnitude = 1.0e15;

        /// What Add() says of the coordinates, whatever the series: a caller asks before it interns a name for a point
        [[nodiscard]] static UIChartResult CheckPoint(double x, double y);

        /// Appends a point to the series @p name, which is made when there is none
        UIChartResult Add(PoolString name, double x, double y);

        /// Keeps the newest @p limit points of the series, now and from now on; the series is made when there is none. 0 and more than kMaxPoints are OutOfRange
        UIChartResult SetLimit(PoolString name, size_t limit);

        /// Drops the points of one series; the series and its limit stay
        /// @return false when there is no such series
        bool Clear(PoolString name);

        /// Drops every series with its limit (the end of a Play, and tests between cases)
        void Clear();

        [[nodiscard]] bool Has(PoolString name) const;

        /// Empty when there is no such series
        [[nodiscard]] UIChartPoints Read(PoolString name) const;

        [[nodiscard]] uint64_t GetSeriesVersion(PoolString name) const;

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

        [[nodiscard]] Series* Find(PoolString name);
        [[nodiscard]] const Series* Find(PoolString name) const;

        /// @return null when kMaxSeries series live
        [[nodiscard]] Series* FindOrMake(PoolString name);

        Vector<Series> _series;
        uint64_t _version = 0;
    };

}  // namespace BECore
