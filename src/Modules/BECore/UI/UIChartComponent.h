#pragma once

#include <BECore/Math/Rect.h>
#include <BECore/Math/Vec2.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Renderer/GeometryDetail.h>
#include <BECore/Renderer/GeometryVertex.h>
#include <BECore/UI/UIChartMath.h>
#include <BECore/UI/UIColor.h>
#include <BECore/UI/UIComponent.h>

namespace BECore {

    CORE_ENUM(UIChartMode, uint8_t, Line, Points, Both)

    /// One series of a chart: which series of `UIChartData` it draws and how
    struct UIChartSeries {
        BE_CLASS(UIChartSeries)

        BE_REFLECT_FIELD PoolString data;                                             ///< the name of the series in `UIChartData`; a name with no series draws nothing
        BE_REFLECT_FIELD String label;                                                ///< what the legend calls it; empty: the name of the data
        BE_REFLECT_FIELD UIColor color;                                               ///< transparent: the colour of the palette at the position in the list
        BE_REFLECT_FIELD UIChartMode mode = UIChartMode::Line;                        ///< a line, a mark per point, or both
        BE_REFLECT_FIELD BE_FIELD_ATTRS(range(0, 32), step(0.5)) float width = 2.0f;  ///< of the line in UI units, the marks follow it; 0 draws nothing

        [[nodiscard]] bool operator==(const UIChartSeries&) const = default;
    };

    /**
     * @brief The chart of series of `UIChartData` in the rect of its element: grid lines, the two axes and each series as a line, as marks or as both, over the element's own box.
     * `<component type="UIChartComponent"><series><item data="foxes" color="255,120,40,255"/></series></component>` on a plain `UIElement`. It takes no input.
     *
     * It reads the store at the draw, keeps no data and writes none: a point the app added shows at the next draw with no `Invalidate()`. The geometry is made again only when what it was made
     * from moved (the versions of the shown series, the rect, the pixels per unit, the fields, the colours a theme resolved), into buffers it keeps, so an edit of a field shows without a
     * layout and a steady frame costs a comparison. The math is `UIChartMath`: the ranges, the ticks, a line reduced to a few corners per pixel column and cut to the plot.
     */
    class UIChartComponent : public UIComponent {
        BE_CLASS(UIChartComponent)
    public:
        UIChartComponent() = default;
        ~UIChartComponent() override = default;

        BE_REFLECT_FIELD Vector<UIChartSeries> series;  ///< drawn in this order; past kMaxShownSeries are not
        BE_REFLECT_FIELD Optional<double> xMin;         ///< the left end of the x axis; empty: from the data
        BE_REFLECT_FIELD Optional<double> xMax;         ///< the right end of the x axis; empty: from the data
        BE_REFLECT_FIELD Optional<double> yMin;         ///< the bottom end of the y axis; empty: from the data
        BE_REFLECT_FIELD Optional<double> yMax;         ///< the top end of the y axis; empty: from the data
        BE_REFLECT_FIELD bool grid = true;              ///< lines across the plot at the ticks
        BE_REFLECT_FIELD UIColor axisColor;             ///< transparent: a translucent white
        BE_REFLECT_FIELD UIColor gridColor;             ///< transparent: a fainter white

        static constexpr size_t kMaxShownSeries = UIChartData::kMaxSeries;
        static constexpr float kMaxWidth = 32.0f;      ///< a wider line of a file is cut to it
        static constexpr float kAxisThickness = 1.0f;  ///< of an axis and a grid line in UI units, at least one output pixel
        static constexpr float kMarkWidths = 3.0f;     ///< a mark is a square this many line widths across

        /// The colour of a series that has none, by its position in the list
        [[nodiscard]] static Color GetPaletteColor(size_t position);

        struct Ranges {
            UIChartMath::Range x;
            UIChartMath::Range y;
        };
        /// The ranges the axes show now: the data of the series in the store and the fixed ends. Needs no draw
        [[nodiscard]] Ranges ResolveRanges() const;

        /// The plot and the ranges of the last draw
        [[nodiscard]] const UIChartMath::Mapping& GetMapping() const {
            return _mapping;
        }

        /// How many times the geometry was made: a steady chart makes none
        [[nodiscard]] uint32_t GetBuildCount() const {
            return _buildCount;
        }

        void DrawSelf(IRenderer& renderer, UIElement& owner) override;
        /// Resolves `axisColor`, `gridColor` and the colour of each series
        void ApplyTheme(UIThemes& themes) override;
        void OnRecycled(UIElement& owner) override;

    private:
        /// What the geometry was made from, but for the store: a difference from now makes it again
        struct Inputs {
            Rect area;
            float pixelsPerUnit = 0.0f;
            GeometryDetail detail = GeometryDetail::Full;
            Vector<UIChartSeries> series;
            Optional<double> xMin;
            Optional<double> xMax;
            Optional<double> yMin;
            Optional<double> yMax;
            bool grid = false;
        };

        [[nodiscard]] bool IsCurrent(const Rect& area, float pixelsPerUnit, GeometryDetail detail) const;
        void Remember(const Rect& area, float pixelsPerUnit, GeometryDetail detail);
        /// The part of @p area the data is drawn in
        [[nodiscard]] static Rect LayOut(const Rect& area);
        void Build(const Rect& area, float pixelsPerUnit, GeometryDetail detail);
        void BuildGrid(float pixelsPerUnit);
        void BuildSeries(float pixelsPerUnit, GeometryDetail detail);
        void AppendLine(float width, const Color& color, float pixelsPerUnit, GeometryDetail detail);
        void AppendMarks(float width, const Color& color);

        Inputs _inputs;
        Vector<uint64_t> _versions;  ///< of each shown series when the geometry was made
        bool _built = false;
        uint32_t _buildCount = 0;

        UIChartMath::Mapping _mapping;
        Vector<Rect> _gridLines;
        Vector<Rect> _axes;
        Vector<GeometryVertex> _vertices;
        Vector<int> _indices;
        // Scratch of a build, kept so that the next one allocates nothing
        Vector<Vec2> _corners;
        Vector<UIChartMath::Segment> _segments;
        Vector<Vec2> _marks;
        UIChartMath::Cells _cells;
    };

}  // namespace BECore
