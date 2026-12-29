#pragma once

#include <BECore/Math/Rect.h>
#include <BECore/Math/Vec2.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Renderer/GeometryDetail.h>
#include <BECore/Renderer/GeometryVertex.h>
#include <BECore/UI/UIChartHeatmap.h>
#include <BECore/UI/UIChartMath.h>
#include <BECore/UI/UIChartReadout.h>
#include <BECore/UI/UIChartView.h>
#include <BECore/UI/UIColor.h>
#include <BECore/UI/UIComponent.h>
#include <BECore/UI/UITextPainter.h>
#include <BECore/Utils/FunctionRef.h>

namespace BECore {

    CORE_ENUM(UIChartMode, uint8_t, Line, Points, Both)

    /// The axes of a chart the wheel zooms and a drag pans
    CORE_ENUM(UIChartZoom, uint8_t, None, X, Y, Both)

    /// What a text of a chart is
    CORE_ENUM(UIChartTextRole, uint8_t, XTitle, YTitle, Legend, XTick, YTick, ScaleMin, ScaleMax)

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
     * `<component type="UIChartComponent"><series><item data="foxes" color="255,120,40,255"/></series></component>` on a plain `UIElement`. With `readout` it takes the pointer: over the
     * plot it marks the nearest point of each series and names their values on a plate (`UIChartReadout`). With `zoom` the wheel zooms about the pointer and a drag pans, along the named
     * axes only; what a person moved is a `UIChartView`, runtime state that a mark in the plot drops. With `heatmap` a grid of the store is drawn under the series on the same axes
     * (`UIChartHeatmap`), its area a part of the data, with the bar of its colour scale beside the plot.
     *
     * Around the plot are the numbers of the ticks, the titles of the axes and a legend that names each series by its colour, in the `fontSize` of the element. What has no room is left
     * out rather than drawn over something: the numbers stay longest, then the legend, then the titles.
     *
     * It reads the store at the draw, keeps no data and writes none: a point the app added shows at the next draw with no `Invalidate()`. The geometry is made again only when what it was made
     * from moved (the versions of the shown series and grid, the rect, the pixels per unit, the fields, the colours a theme resolved), into buffers it keeps, so an edit of a field shows without a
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
        /// Off: no axes, grid lines, numbers or titles of the axes, and the plot is the element but for the ink of its series; `legend`, `readout` and `zoom` stay their own
        BE_REFLECT_FIELD bool axes = true;
        BE_REFLECT_FIELD bool grid = true;                      ///< lines across the plot at the ticks
        BE_REFLECT_FIELD UIColor axisColor;                     ///< transparent: a translucent white
        BE_REFLECT_FIELD UIColor gridColor;                     ///< transparent: a fainter white
        BE_REFLECT_FIELD String xTitle;                         ///< under the x axis; may hold `{#key}` and `{var}`
        BE_REFLECT_FIELD String yTitle;                         ///< above the y axis; may hold `{#key}` and `{var}`
        BE_REFLECT_FIELD bool legend = true;                    ///< a row above the plot naming every series
        BE_REFLECT_FIELD UIColor textColor;                     ///< of the numbers, titles and names; transparent: white
        BE_REFLECT_FIELD bool readout = true;                   ///< the value under the pointer; off, the pointer goes through the chart
        BE_REFLECT_FIELD UIChartZoom zoom = UIChartZoom::None;  ///< the axes the wheel zooms and a drag pans
        BE_REFLECT_FIELD PoolString heatmap;                    ///< the name of a grid in `UIChartData`, drawn under the series; empty: none
        BE_REFLECT_FIELD UIColor lowColor;                      ///< of the lower end of the colour scale; transparent: a dark blue
        BE_REFLECT_FIELD UIColor highColor;                     ///< of the upper end of the colour scale; transparent: a light yellow
        BE_REFLECT_FIELD Optional<double> valueMin;             ///< the value of `lowColor`; empty: the least of the cells that are set
        BE_REFLECT_FIELD Optional<double> valueMax;             ///< the value of `highColor`; empty: the greatest of the cells that are set

        static constexpr size_t kMaxShownSeries = UIChartData::kMaxSeries;
        static constexpr float kMaxWidth = 32.0f;      ///< a wider line of a file is cut to it
        static constexpr float kAxisThickness = 1.0f;  ///< of an axis and a grid line in UI units, at least one output pixel
        static constexpr float kMarkWidths = 3.0f;     ///< a mark is a square this many line widths across
        static constexpr double kZoomPerNotch = 0.8;   ///< of the shown span, a notch of the wheel inwards
        static constexpr double kPanPerNotch = 0.1;    ///< of the shown span, a notch of the wheel sideways
        static constexpr float kResetSize = 22.0f;     ///< of the reset mark in the corner of the plot, in UI units
        static constexpr float kResetReach = 8.0f;     ///< around the mark, a press still counts: a finger is wide

        /// The colour of a series that has none, by its position in the list
        [[nodiscard]] static Color GetPaletteColor(size_t position);

        struct Ranges {
            UIChartMath::Range x;
            UIChartMath::Range y;
        };
        /// The ranges the axes show now: the data of the series and the area of the grid in the store and the fixed ends, or what a person moved an axis to. Needs no draw
        [[nodiscard]] Ranges ResolveRanges() const;

        /// The values the ends of the heat map's colour scale stand for now; empty without a grid, and while neither a set cell nor a fixed end gives one. Needs no draw
        [[nodiscard]] Optional<UIChartMath::Range> ResolveScale() const;

        /**
         * @brief What the pointer is on, from the store as it is now on the plot of the last draw. The drawing asks it too, so what it answers is what a person sees.
         * @param cell   the set cell of the heat map under the pointer, counted from 0 at the bottom left, before the series
         * @param point  the point read of a drawn series, with its position in `series`
         * @return the data under the pointer; empty, with no call made, when there is no pointer over the plot or `readout` is off
         */
        [[nodiscard]] Optional<UIChartPoint> ReadPointer(FunctionRef<void(UIChartHeatmap::Index, float)> cell, FunctionRef<void(size_t, const UIChartPoint&)> point) const;

        /// An axis holds a range a person zoomed or dragged it to
        [[nodiscard]] bool IsViewMoved() const {
            return _view.IsMoved();
        }

        /// The mark that returns to the automatic ranges, as the last draw placed it; empty while no axis is moved
        [[nodiscard]] const Rect& GetResetMark() const {
            return _resetMark;
        }

        /// What the legend calls the series at @p index of `series`, as it reads now. Needs no draw. The view ends at the next call for that series and at the next draw
        [[nodiscard]] StringView GetSeriesName(size_t index);

        /// The plot and the ranges of the last draw
        [[nodiscard]] const UIChartMath::Mapping& GetMapping() const {
            return _mapping;
        }

        /// The texts the last draw had room for, with their rects in canvas units
        void ForEachText(FunctionRef<void(UIChartTextRole, StringView, const Rect&)> visit) const;

        /// The cells and the scale bar of the last draw
        [[nodiscard]] const UIChartHeatmap& GetHeatmap() const {
            return _heatmap;
        }

        /// How many times the geometry was made: a steady chart makes none
        [[nodiscard]] uint32_t GetBuildCount() const {
            return _buildCount;
        }

        /// The value under the pointer as the last draw showed it
        [[nodiscard]] const UIChartReadout& GetReadout() const {
            return _readout;
        }

        void DrawSelf(IRenderer& renderer, UIElement& owner) override;
        void OnPointerOver(UIElement& owner, float x, float y) override;
        void OnPointerOut(UIElement& owner) override;
        [[nodiscard]] bool TakesPointer() const override;
        /// A press on the reset mark returns to the automatic ranges; one on the plot may begin a drag
        void OnPress(UIElement& owner, float x, float y) override;
        void OnDrag(UIElement& owner, float x, float y) override;
        bool OnWheel(UIElement& owner, float x, float y, float dx, float dy) override;
        [[nodiscard]] bool ClaimsDrag(const UIElement& owner, bool horizontal) const override;
        [[nodiscard]] bool MakesInteractive() const override;
        /// Resolves `axisColor`, `gridColor`, `textColor`, `lowColor`, `highColor` and the colour of each series
        void ApplyTheme(UIThemes& themes) override;
        void OnRecycled(UIElement& owner) override;

    private:
        /// What a draw gives the layout
        struct Frame {
            Rect area;
            float pixelsPerUnit = 0.0f;  ///< at rest (`ViewTransform::RestScale()`)
            GeometryDetail detail = GeometryDetail::Full;
            float fontSize = 0.0f;
            /// `UIChartHeatmap::Pixels::perUnit`: of this draw, not at rest, since the edges are snapped with it; zero with no `heatmap`, so that a transition rebuilds no plain chart
            float heatmapPerUnit = 0.0f;
            Vec2 phase;  ///< `UIChartHeatmap::Pixels::phase`; zero with no `heatmap`, so that a camera that moves rebuilds no plain chart
            Vec2 whole;  ///< `UIChartHeatmap::Pixels::whole`, zero likewise

            [[nodiscard]] bool operator==(const Frame&) const = default;
        };

        /// What the geometry was made from, but for the store and the texts: a difference from now makes it again
        struct Inputs {
            Frame frame;
            Vector<UIChartSeries> series;
            Optional<double> xMin;
            Optional<double> xMax;
            Optional<double> yMin;
            Optional<double> yMax;
            bool axes = false;
            bool grid = false;
            bool legend = false;
            uint32_t viewRevision = 0;
            PoolString heatmap;
            UIColor lowColor;
            UIColor highColor;
            Optional<double> valueMin;
            Optional<double> valueMax;
            uint64_t gridVersion = 0;
        };

        /// A press on the plot and the drag it may become
        struct Drag {
            Vec2 last;            ///< where the press was, or the drag last moved the view from
            bool moving = false;  ///< the pointer went past the slop along a zoomed axis
        };

        /// One text and the painter that keeps its layout from frame to frame
        struct Label {
            UITextPainter painter;
            String shown;  ///< the text as it is drawn, its placeholders expanded
            Rect area;     ///< empty: there was no room for it
            UIChartTextRole role = UIChartTextRole::XTick;
        };

        /// The mark of a series in the legend
        struct Swatch {
            Rect area;
            Color color;
        };

        /// Where the legend begins in `_labels`, after the two titles; the numbers of the ticks follow it
        static constexpr size_t kFirstLegendLabel = 2;

        [[nodiscard]] bool IsCurrent(const Frame& frame) const;
        void Remember(const Frame& frame);
        [[nodiscard]] size_t ShownSeries() const;
        /// The data of the shown series, the area of the grid and the fixed ends, whatever a person moved
        [[nodiscard]] Ranges ResolveAutomatic() const;
        /// The grid `heatmap` names; no columns without one
        [[nodiscard]] UIChartGrid ReadHeatmap() const;
        /// Some shown series has a point, or there is a grid
        [[nodiscard]] bool HasData() const;
        [[nodiscard]] Color LowColor() const;
        [[nodiscard]] Color HighColor() const;
        [[nodiscard]] bool MovesX() const {
            return zoom == UIChartZoom::X || zoom == UIChartZoom::Both;
        }
        [[nodiscard]] bool MovesY() const {
            return zoom == UIChartZoom::Y || zoom == UIChartZoom::Both;
        }
        /// On the plot of the last draw
        [[nodiscard]] bool IsOnPlot(Vec2 at) const;
        /// Lets an axis go back to the data when `zoom` does not name it or there is nothing to show
        void DropStaleView();
        [[nodiscard]] Label& LabelAt(size_t index);
        /// Brings the titles and the names of the legend up to the variables and the language
        /// @return true when one reads otherwise than before, so the layout has to be made again
        [[nodiscard]] bool RefreshTexts();
        /// Takes @p shown as the text of @p label
        /// @return true when it was another one
        static bool Show(Label& label, StringView shown);
        /// Places the texts around the plot, sets the ticks and the part of the area the data is drawn in
        void LayOut(const Frame& frame, const Ranges& ranges, bool hasGrid);
        /// Places the names with their marks in rows at the top of the area
        /// @return the height the rows take
        [[nodiscard]] float LayOutLegend(const Frame& frame, size_t maxRows, float line);
        /// How far the widest line or mark of the shown series reaches past its point, in UI units
        [[nodiscard]] float SeriesReach(float pixelsPerUnit) const;
        /// Makes the numbers of the y axis beside the plot and takes their width from it, when it can spare it
        void LayOutYTicks(const Frame& frame, float line);
        void LayOutXTicks(const Frame& frame, float line, float top);
        /// Places the bar of the colour scale and its numbers beside the plot and takes their width from it
        /// @return false when the plot cannot spare it
        bool LayOutScale(float fontSize, float pixelsPerUnit, float line);
        /// @return the label after the last one in use, with no place yet
        [[nodiscard]] Label& NextLabel(UIChartTextRole role);
        void Build(const Frame& frame);
        void BuildGrid(float pixelsPerUnit);
        void BuildHeatmap(const Frame& frame, const UIChartGrid& shown);
        void BuildSeries(float pixelsPerUnit, GeometryDetail detail);
        void AppendLine(float width, const Color& color, float pixelsPerUnit, GeometryDetail detail);
        void AppendMarks(float width, const Color& color);
        void BuildResetMark();
        void DrawTexts(IRenderer& renderer, float fontSize);
        /// Makes the marks and the plate again when the pointer or the geometry moved
        void UpdateReadout(const Frame& frame);

        Inputs _inputs;
        Vector<uint64_t> _versions;  ///< of each shown series when the geometry was made
        bool _built = false;
        uint32_t _buildCount = 0;

        UIChartMath::Mapping _mapping;
        UIChartMath::Ticks _xTicks;
        UIChartMath::Ticks _yTicks;
        Vector<UniquePtr<Label>> _labels;  ///< never shrinks: a label keeps its painter
        size_t _labelCount = 0;            ///< of `_labels`, those of the last layout
        UITextPainter _probe;              ///< measures the height of a line
        float _lineHeight = 0.0f;          ///< of the last layout; 0 with no font
        UIChartHeatmap _heatmap;
        Optional<UIChartMath::Range> _scale;  ///< of the colours, empty with nothing to give it
        UIChartMath::Ticks _scaleTicks;       ///< what the values of the cells are rounded by
        Rect _scaleBar;
        UIChartReadout _readout;
        UIChartView _view;
        Optional<Drag> _drag;  ///< of the press that is held on the plot; a release tells nothing, the next press starts anew
        Rect _resetMark;
        Vector<GeometryVertex> _resetVertices;
        Vector<int> _resetIndices;
        Vector<Swatch> _swatches;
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
