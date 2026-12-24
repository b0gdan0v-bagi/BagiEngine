#include "UIChartMath.h"

#include <BECore/UI/UIGeometryBounds.h>
#include <cmath>

namespace BECore::UIChartMath {

    namespace {

        /// A span under these, the second a share of the larger end, is one value
        constexpr double kMinSpan = 1.0e-12;
        constexpr double kMinRelativeSpan = 1.0e-12;

        /// The room given to each side of a lone value, as a share of it, and the room of one too close to zero for its share to make a span
        constexpr double kPadShare = 0.5;
        constexpr double kPadOfZero = 1.0;
        constexpr double kZeroBelow = 10.0 * kMinSpan;

        /// Few enough for a short axis, and enough that a step (at most 2.5 wished intervals) is shorter than the range and so hits it
        constexpr uint32_t kMinTickIntervals = 3;

        /// A multiple of the step that misses an end of the range by this share of a step, a rounding error, is still a tick
        constexpr double kTickSlack = 1.0e-6;

        /// The digits a value read between the ticks has beyond those of the step
        constexpr int32_t kFinerDigits = 2;

        double Clamp(double value) {
            return std::clamp(value, -UIChartData::kMaxMagnitude, UIChartData::kMaxMagnitude);
        }

        void Widen(Optional<Range>& range, double value) {
            if (!range) {
                range = Range{value, value};
                return;
            }
            range->min = std::min(range->min, value);
            range->max = std::max(range->max, value);
        }

        Optional<double> TakeEnd(Optional<double> end) {
            if (!end || !std::isfinite(*end)) {
                return {};
            }
            return Clamp(*end);
        }

        double PadOf(double value) {
            return std::abs(value) >= kZeroBelow ? std::abs(value) * kPadShare : kPadOfZero;
        }

        float Place(double origin, double length, double value, const Range& range) {
            const double span = range.max - range.min;
            const double at = origin + (span > 0.0 ? (value - range.min) / span : 0.0) * length;
            if (std::isnan(at)) {
                return 0.0f;
            }
            return static_cast<float>(std::clamp(at, -static_cast<double>(kMaxMapped), static_cast<double>(kMaxMapped)));
        }

        /// The pixels per canvas unit along a side of the plot, coarsened so that the side has at most kMaxPixels of them
        double PixelScale(float side, float pixelsPerUnit) {
            const double scale = std::isfinite(pixelsPerUnit) ? std::clamp(pixelsPerUnit, UIBounds::kMinScale, UIBounds::kMaxScale) : 1.0f;
            return std::min(scale, static_cast<double>(kMaxPixels) / side);
        }

        int32_t PixelCount(float side, double scale) {
            return std::clamp(static_cast<int32_t>(std::ceil(side * scale)), 1, static_cast<int32_t>(kMaxPixels));
        }

        bool IsEmptyPlot(const Rect& plot) {
            return !(plot.w > 0.0f && plot.h > 0.0f);
        }

        /// Whether a mapped point is on the plot, its edges included
        bool IsInPlot(const Rect& plot, const Vec2& at) {
            return at.x >= plot.x && at.x <= plot.x + plot.w && at.y >= plot.y && at.y <= plot.y + plot.h;
        }

        /// The first point inside the plot with the least @p distance of its mapped place
        template <typename TDistance>
        Optional<size_t> FindLeast(const UIChartPoints& points, const Mapping& map, TDistance&& distance) {
            Optional<size_t> found;
            float least = 0.0f;
            for (size_t i = 0; i < points.size(); ++i) {
                const UIChartPoint& point = points[i];
                if (!std::isfinite(point.x) || !std::isfinite(point.y)) {
                    continue;
                }
                const Vec2 at{map.X(point.x), map.Y(point.y)};
                if (!IsInPlot(map.plot, at)) {
                    continue;
                }
                const float away = distance(at);
                if (!found || away < least) {
                    found = i;
                    least = away;
                }
            }
            return found;
        }

        void FormatNumber(double value, int32_t stepExponent, String& out) {
            struct Unit {
                int32_t exponent;
                double size;
                char suffix;
            };
            static constexpr Unit kUnits[] = {{12, 1.0e12, 'T'}, {9, 1.0e9, 'G'}, {6, 1.0e6, 'M'}};
            constexpr int32_t kMaxDecimals = 17;
            constexpr size_t kBufferSize = 64;

            int32_t unitExponent = 0;
            char suffix = '\0';
            for (const Unit& unit : kUnits) {
                if (std::abs(value) >= unit.size) {
                    value /= unit.size;
                    unitExponent = unit.exponent;
                    suffix = unit.suffix;
                    break;
                }
            }

            char buffer[kBufferSize];
            const int32_t decimals = std::clamp(unitExponent - stepExponent, 0, kMaxDecimals);
            const auto result = std::to_chars(buffer, buffer + kBufferSize, value, std::chars_format::fixed, decimals);
            if (result.ec != std::errc{} || !std::isfinite(value)) {
                out.assign("0");
                return;
            }
            char* end = result.ptr;
            if (std::find(buffer, end, '.') != end) {
                while (end[-1] == '0') {
                    --end;
                }
                if (end[-1] == '.') {
                    --end;
                }
            }
            // A negative value that rounds to nothing has no sign
            const char* begin = end - buffer == 2 && buffer[0] == '-' && buffer[1] == '0' ? buffer + 1 : buffer;
            out.assign(begin, end);
            if (suffix != '\0') {
                out.push_back(suffix);
            }
        }

        struct Corner {
            size_t index = 0;
            Vec2 at;
        };

        /// What is kept of the consecutive points of one pixel column
        struct Column {
            int32_t column = 0;
            Corner first;
            Corner lowest;
            Corner highest;
            Corner last;

            void Flush(Vector<Vec2>& out) const {
                out.push_back(first.at);
                const bool lowestFirst = lowest.index < highest.index;
                const Corner& early = lowestFirst ? lowest : highest;
                const Corner& late = lowestFirst ? highest : lowest;
                if (early.index != first.index && early.index != last.index) {
                    out.push_back(early.at);
                }
                if (late.index != early.index && late.index != first.index && late.index != last.index) {
                    out.push_back(late.at);
                }
                if (last.index != first.index) {
                    out.push_back(last.at);
                }
            }
        };

        /// Liang-Barsky: cuts @p segment to the rect of the four edges, false when nothing of it is inside
        bool Clip(Segment& segment, double left, double top, double right, double bottom) {
            const double x = segment.a.x;
            const double y = segment.a.y;
            const double dx = segment.b.x - x;
            const double dy = segment.b.y - y;
            double enter = 0.0;
            double leave = 1.0;
            const double directions[] = {-dx, dx, -dy, dy};
            const double distances[] = {x - left, right - x, y - top, bottom - y};
            for (size_t edge = 0; edge < std::size(directions); ++edge) {
                if (directions[edge] == 0.0) {
                    if (distances[edge] < 0.0) {
                        return false;
                    }
                    continue;
                }
                const double at = distances[edge] / directions[edge];
                if (directions[edge] < 0.0) {
                    enter = std::max(enter, at);
                } else {
                    leave = std::min(leave, at);
                }
            }
            if (enter > leave) {
                return false;
            }
            const auto point = [&](double at) { return Vec2{static_cast<float>(std::clamp(x + at * dx, left, right)), static_cast<float>(std::clamp(y + at * dy, top, bottom))}; };
            segment = {point(enter), point(leave)};
            return segment.a.x != segment.b.x || segment.a.y != segment.b.y;
        }

    }  // namespace

    bool IsUsable(const Range& range) {
        const double span = range.max - range.min;
        return std::isfinite(span) && span >= std::max(kMinSpan, std::max(std::abs(range.min), std::abs(range.max)) * kMinRelativeSpan);
    }

    void Extent::Add(const UIChartPoints& points) {
        for (size_t i = 0; i < points.size(); ++i) {
            const UIChartPoint& point = points[i];
            if (std::isfinite(point.x) && std::isfinite(point.y)) {
                Widen(x, Clamp(point.x));
                Widen(y, Clamp(point.y));
            }
        }
    }

    void Extent::Add(const UIChartArea& area) {
        for (const double end : {area.x0, area.x1}) {
            if (std::isfinite(end)) {
                Widen(x, Clamp(end));
            }
        }
        for (const double end : {area.y0, area.y1}) {
            if (std::isfinite(end)) {
                Widen(y, Clamp(end));
            }
        }
    }

    Range ResolveRange(const Optional<Range>& data, Optional<double> fixedMin, Optional<double> fixedMax) {
        const Optional<double> low = TakeEnd(fixedMin);
        const Optional<double> high = TakeEnd(fixedMax);
        Range range = data.value_or(Range{});
        range = {low ? *low : range.min, high ? *high : range.max};
        if (low && high && range.min > range.max) {
            range = {range.max, range.min};
        }
        if (IsUsable(range)) {
            return range;
        }
        if (low && !high) {
            return {range.min, range.min + PadOf(range.min)};
        }
        if (high && !low) {
            return {range.max - PadOf(range.max), range.max};
        }
        const double centre = 0.5 * range.min + 0.5 * range.max;
        return {centre - PadOf(centre), centre + PadOf(centre)};
    }

    double Ticks::Value(uint32_t index) const {
        const double value = static_cast<double>(first + index) * step;
        return value == 0.0 ? 0.0 : value;  // no -0
    }

    Ticks MakeTicks(const Range& range, float axisPixels, float spacingPixels) {
        if (!IsUsable(range) || std::max(std::abs(range.min), std::abs(range.max)) > 2.0 * UIChartData::kMaxMagnitude) {
            return {};
        }
        const float wished = axisPixels / spacingPixels;
        uint32_t intervals = kMinTickIntervals;
        if (wished > static_cast<float>(kMinTickIntervals)) {
            intervals = wished < static_cast<float>(kMaxTickIntervals) ? static_cast<uint32_t>(wished) : kMaxTickIntervals;
        }

        const double raw = (range.max - range.min) / intervals;
        int32_t exponent = static_cast<int32_t>(std::floor(std::log10(raw)));
        const double mantissa = raw / std::pow(10.0, exponent);
        double nice = 1.0;
        if (mantissa > 5.0 + kTickSlack) {
            ++exponent;
        } else if (mantissa > 2.0 + kTickSlack) {
            nice = 5.0;
        } else if (mantissa > 1.0 + kTickSlack) {
            nice = 2.0;
        }

        Ticks ticks;
        ticks.step = nice * std::pow(10.0, exponent);
        ticks.stepExponent = exponent;
        ticks.first = static_cast<int64_t>(std::ceil(range.min / ticks.step - kTickSlack));
        const int64_t last = static_cast<int64_t>(std::floor(range.max / ticks.step + kTickSlack));
        ticks.count = static_cast<uint32_t>(std::clamp<int64_t>(last - ticks.first + 1, 0, kMaxTickIntervals + 1));
        return ticks;
    }

    void FormatTick(const Ticks& ticks, uint32_t index, String& out) {
        FormatNumber(ticks.Value(index), ticks.stepExponent, out);
    }

    void FormatValue(double value, const Ticks& ticks, String& out) {
        FormatNumber(value, ticks.stepExponent - kFinerDigits, out);
    }

    float Mapping::X(double value) const {
        return Place(plot.x, plot.w, value, x);
    }

    float Mapping::Y(double value) const {
        return Place(static_cast<double>(plot.y) + plot.h, -static_cast<double>(plot.h), value, y);
    }

    double Mapping::XAt(float canvasX) const {
        return plot.w > 0.0f ? x.min + (static_cast<double>(canvasX) - plot.x) / plot.w * (x.max - x.min) : x.min;
    }

    double Mapping::YAt(float canvasY) const {
        return plot.h > 0.0f ? y.min + (static_cast<double>(plot.y) + plot.h - canvasY) / plot.h * (y.max - y.min) : y.min;
    }

    Optional<size_t> FindNearestX(const UIChartPoints& points, const Mapping& map, float canvasX) {
        return FindLeast(points, map, [canvasX](const Vec2& at) { return std::abs(at.x - canvasX); });
    }

    Optional<size_t> FindNearest(const UIChartPoints& points, const Mapping& map, Vec2 pointer) {
        return FindLeast(points, map, [pointer](const Vec2& at) {
            const Vec2 delta = at - pointer;
            return delta.x * delta.x + delta.y * delta.y;
        });
    }

    void ReduceLine(const UIChartPoints& points, const Mapping& map, float pixelsPerUnit, Vector<Vec2>& out) {
        out.clear();
        const Rect plot = UIBounds::Bound(map.plot);
        if (IsEmptyPlot(plot)) {
            return;
        }
        const double scale = PixelScale(plot.w, pixelsPerUnit);
        const int32_t columns = PixelCount(plot.w, scale);

        Column column;
        bool open = false;
        for (size_t i = 0; i < points.size(); ++i) {
            const UIChartPoint& point = points[i];
            if (!std::isfinite(point.x) || !std::isfinite(point.y)) {
                continue;
            }
            const Corner corner{i, {map.X(point.x), map.Y(point.y)}};
            // All that lies left of the plot is one column and all that lies right of it another, so what is off screen costs a few corners
            const double pixel = (static_cast<double>(corner.at.x) - plot.x) * scale;
            int32_t index = -1;
            if (pixel > plot.w * scale) {
                index = columns;
            } else if (pixel >= 0.0) {
                index = std::min(static_cast<int32_t>(pixel), columns - 1);
            }

            if (open && index == column.column) {
                // Canvas y grows downwards
                if (corner.at.y > column.lowest.at.y) {
                    column.lowest = corner;
                }
                if (corner.at.y < column.highest.at.y) {
                    column.highest = corner;
                }
                column.last = corner;
                continue;
            }
            if (open) {
                column.Flush(out);
            }
            column = {index, corner, corner, corner, corner};
            open = true;
        }
        if (open) {
            column.Flush(out);
        }
    }

    void ClipLine(Span<const Vec2> line, const Rect& plot, Vector<Segment>& out) {
        out.clear();
        const Rect rect = UIBounds::Bound(plot);
        if (IsEmptyPlot(rect)) {
            return;
        }
        const double left = rect.x;
        const double top = rect.y;
        const double right = static_cast<double>(rect.x) + rect.w;
        const double bottom = static_cast<double>(rect.y) + rect.h;
        const auto finite = [](const Vec2& at) { return std::isfinite(at.x) && std::isfinite(at.y); };
        for (size_t i = 1; i < line.size(); ++i) {
            Segment segment{line[i - 1], line[i]};
            if (finite(segment.a) && finite(segment.b) && Clip(segment, left, top, right, bottom)) {
                out.push_back(segment);
            }
        }
    }

    void ReducePoints(const UIChartPoints& points, const Mapping& map, float pixelsPerUnit, Cells& cells, Vector<Vec2>& out) {
        out.clear();
        const Rect plot = UIBounds::Bound(map.plot);
        if (IsEmptyPlot(plot)) {
            return;
        }
        const double scaleX = PixelScale(plot.w, pixelsPerUnit);
        const double scaleY = PixelScale(plot.h, pixelsPerUnit);
        const int32_t columns = PixelCount(plot.w, scaleX);
        const int32_t rows = PixelCount(plot.h, scaleY);
        constexpr size_t kBits = 64;
        cells.bits.assign((static_cast<size_t>(columns) * static_cast<size_t>(rows) + kBits - 1) / kBits, 0);

        for (size_t i = 0; i < points.size(); ++i) {
            const UIChartPoint& point = points[i];
            if (!std::isfinite(point.x) || !std::isfinite(point.y)) {
                continue;
            }
            const Vec2 at{map.X(point.x), map.Y(point.y)};
            if (!IsInPlot(plot, at)) {
                continue;
            }
            const int32_t column = std::min(static_cast<int32_t>((static_cast<double>(at.x) - plot.x) * scaleX), columns - 1);
            const int32_t row = std::min(static_cast<int32_t>((static_cast<double>(at.y) - plot.y) * scaleY), rows - 1);
            const size_t cell = static_cast<size_t>(row) * static_cast<size_t>(columns) + static_cast<size_t>(column);
            const uint64_t mask = uint64_t{1} << (cell % kBits);
            if ((cells.bits[cell / kBits] & mask) == 0) {
                cells.bits[cell / kBits] |= mask;
                out.push_back(at);
            }
        }
    }

}  // namespace BECore::UIChartMath
