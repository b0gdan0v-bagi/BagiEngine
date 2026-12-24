#pragma once

#include <BECore/Math/Rect.h>
#include <BECore/Math/Vec2.h>
#include <BECore/Types/Types.h>
#include <BECore/UI/UIChartData.h>
#include <cstdint>

/**
 * @brief The pure part of a chart: from the points of a series and a plot rect to what is drawn. No scene, window or renderer.
 *
 * A caller gathers the Extent of the series it shows, resolves one Range per axis, makes a Mapping of them over the plot rect and takes the ticks, the reduced lines
 * or the marks from it. Data y grows upwards, canvas y downwards. Whatever the points, ranges and rects hold, nothing NaN or infinite comes out; a point with a
 * non-finite coordinate is passed over, so a line joins its neighbours. The output buffers are the caller's: once grown, filling them again allocates nothing.
 */
namespace BECore::UIChartMath {

    /// The most intervals an axis is cut into
    inline constexpr uint32_t kMaxTickIntervals = 50;
    /// The most pixel columns or rows a reduction tells apart; a larger plot is reduced by coarser ones
    inline constexpr uint32_t kMaxPixels = 4096;
    /// The bound of a mapped coordinate, in canvas units: a point far outside the range stays a number
    inline constexpr float kMaxMapped = 1.0e9f;

    /// The interval of data values an axis shows
    struct Range {
        double min = 0.0;
        double max = 1.0;
    };

    /// Whether @p range is wide enough to be divided: finite, and not so narrow against its magnitude that its ticks would be rounding noise
    [[nodiscard]] bool IsUsable(const Range& range);

    /// What the data of the shown series span, each axis on its own; empty without a point
    struct Extent {
        Optional<Range> x;
        Optional<Range> y;

        void Add(const UIChartPoints& points);
        /// The whole of @p area, as a grid spans it
        void Add(const UIChartArea& area);
    };

    /**
     * The range an axis shows: the extent of the data (0 to 1 without any), with each fixed end that is given (a non-finite one is not) in its place. The answer is
     * always usable: two fixed ends the wrong way round are swapped, one fixed end stays and the other moves away from it when the data leave no room, and data of one
     * value get room on both sides.
     */
    [[nodiscard]] Range ResolveRange(const Optional<Range>& data, Optional<double> fixedMin, Optional<double> fixedMax);

    /// Ticks at the multiples of 1, 2 or 5 times a power of ten that lie in a range
    struct Ticks {
        double step = 0.0;
        int64_t first = 0;  ///< the first tick is `first * step`
        uint32_t count = 0;
        int32_t stepExponent = 0;  ///< the power of ten of the step, which says how many decimals a label needs

        [[nodiscard]] double Value(uint32_t index) const;
    };

    /// @p axisLength over @p spacing is the number of intervals wished for, so a longer axis gets more ticks: only their ratio matters, both in one unit. No ticks for a range that is not usable
    [[nodiscard]] Ticks MakeTicks(const Range& range, float axisLength, float spacing);

    /// The label of a tick into @p out: the shortest exact decimal text, millions and more as `M`, `G`, `T`. @p out keeps its capacity
    void FormatTick(const Ticks& ticks, uint32_t index, String& out);

    /// A value read between the ticks, into @p out as FormatTick writes, rounded two digits finer than the step of @p ticks
    void FormatValue(double value, const Ticks& ticks, String& out);

    /// Data to canvas units: `x.min` is at the left edge of the plot, `y.min` at its bottom edge
    struct Mapping {
        Rect plot;
        Range x;
        Range y;

        [[nodiscard]] float X(double value) const;
        [[nodiscard]] float Y(double value) const;

        /// The data value at @p canvasX, the reverse of X()
        [[nodiscard]] double XAt(float canvasX) const;
        [[nodiscard]] double YAt(float canvasY) const;
    };

    struct Segment {
        Vec2 a;
        Vec2 b;
    };

    /**
     * The corners of the line through @p points, in canvas units, into @p out (cleared). Consecutive points that fall in one pixel column become at most the first, the
     * lowest, the highest and the last of them, in their order, so a peak survives and a series whose x goes forward costs at most four corners a column whatever its
     * length. The corners are not cut to the plot (ClipLine does). Nothing for an empty plot.
     */
    void ReduceLine(const UIChartPoints& points, const Mapping& map, float pixelsPerUnit, Vector<Vec2>& out);

    /// The segments between consecutive corners of @p line, cut to @p plot, into @p out (cleared); what lies outside gives none
    void ClipLine(Span<const Vec2> line, const Rect& plot, Vector<Segment>& out);

    /// The pixel cells already marked, kept by the caller so that marking allocates nothing after the first time
    struct Cells {
        Vector<uint64_t> bits;
    };

    /// The places of the marks of @p points inside the plot into @p out (cleared): one for each occupied pixel cell, that of the first point in it
    void ReducePoints(const UIChartPoints& points, const Mapping& map, float pixelsPerUnit, Cells& cells, Vector<Vec2>& out);

    /// The index of the point inside the plot whose x is nearest to @p canvasX on screen, the first of equally near ones; empty when no point is inside
    [[nodiscard]] Optional<size_t> FindNearestX(const UIChartPoints& points, const Mapping& map, float canvasX);

    /// The same by the distance on screen to @p at
    [[nodiscard]] Optional<size_t> FindNearest(const UIChartPoints& points, const Mapping& map, Vec2 at);

}  // namespace BECore::UIChartMath
