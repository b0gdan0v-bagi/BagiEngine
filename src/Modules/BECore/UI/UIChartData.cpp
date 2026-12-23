#include "UIChartData.h"

#include <EASTL/algorithm.h>
#include <cmath>

namespace BECore {

    namespace {

        constexpr size_t kFirstCapacity = 16;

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

    bool UIChartData::Clear(PoolString name) {
        Series* const series = Find(name);
        if (series == nullptr) {
            return false;
        }
        if (!series->points.empty()) {
            series->points.clear();
            series->head = 0;
            series->version = ++_version;
        }
        return true;
    }

    void UIChartData::Clear() {
        for (Series& series : _series) {
            series.points.clear();
            series.head = 0;
            series.limit = kMaxPoints;
            series.version = 0;
            series.live = false;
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

    UIChartData::Series* UIChartData::Find(PoolString name) {
        for (Series& series : _series) {
            if (series.live && series.name == name) {
                return &series;
            }
        }
        return nullptr;
    }

    const UIChartData::Series* UIChartData::Find(PoolString name) const {
        return const_cast<UIChartData*>(this)->Find(name);
    }

    UIChartData::Series* UIChartData::FindOrMake(PoolString name) {
        if (Series* const found = Find(name)) {
            return found;
        }
        // The slot the name had before has the buffer its points fit in
        Series* slot = nullptr;
        for (Series& series : _series) {
            if (!series.live && (slot == nullptr || series.name == name)) {
                slot = &series;
            }
        }
        if (slot == nullptr) {
            if (_series.size() >= kMaxSeries) {
                return nullptr;
            }
            slot = &_series.emplace_back();
        }
        slot->name = name;
        slot->live = true;
        return slot;
    }

}  // namespace BECore
