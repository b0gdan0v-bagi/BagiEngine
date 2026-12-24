#pragma once

#include <BECore/Math/Color.h>
#include <BECore/Math/Rect.h>
#include <BECore/Math/Vec2.h>
#include <BECore/UI/UIChartMath.h>
#include <BECore/UI/UITextPainter.h>
#include <BECore/Utils/FunctionRef.h>

namespace BECore {

    class IRenderer;

    /// The one-line texts of a chart, drawn as they are
    namespace UIChartText {

        [[nodiscard]] UITextParams Params(StringView text, float fontSize);

        /// The size of @p text in one line, with room for the rounding of its draw; `{0, 0}` when it cannot be drawn
        [[nodiscard]] Vec2 Measure(UITextPainter& painter, StringView text, float fontSize, float pixelsPerUnit);

    }  // namespace UIChartText

    /**
     * @brief The value under the pointer of a chart: a mark on the nearest point of each series and a plate with the pointer's x, the value of the heat map's cell and that of each series.
     *
     * It keeps the pointer's place and what was made for it, no data: Begin() says when the pointer or the chart's build moved, and the owner then gives the grid and each series again
     * (AddCell, Add), so the answer follows new data under a still pointer. A line is read at the point whose x is nearest, marks by the distance on screen. Nothing is read outside the plot.
     * Once the buffers have grown, making it again with texts of the same length and drawing it allocate nothing.
     */
    class UIChartReadout {
    public:
        static constexpr float kMinMarkSize = 7.0f;  ///< of the square on a point, in UI units, also for a thin line
        static constexpr float kMarkRing = 1.5f;     ///< around the square, at least one output pixel

        /// The pointer is at @p pointer, in canvas units
        void MoveTo(Vec2 pointer) {
            _pointer = pointer;
        }

        /// The pointer is gone
        void Forget();

        /**
         * @brief Starts it again when the pointer or @p build (a number that moves with the chart's data and layout) differs from what it was made for.
         * @return true when the data are to be given now, with AddCell(), Add() and then Place()
         */
        [[nodiscard]] bool Begin(uint32_t build, const UIChartMath::Mapping& mapping, const UIChartMath::Ticks& xTicks, const UIChartMath::Ticks& yTicks);

        /**
         * @brief The cell of the heat map under the pointer, before the series so that a low plate keeps it; nothing over an unset cell or outside the grid.
         * @param ticks  what its value is rounded by; its colour is that of its level on @p scale
         */
        void AddCell(const UIChartGrid& grid, StringView name, const UIChartMath::Ticks& ticks, const UIChartMath::Range& scale, const Color& low, const Color& high);

        /// One series in the order of the plate; one with no point on the plot is left out. @p byDistance: the point nearest on screen rather than in x
        void Add(const UIChartPoints& points, bool byDistance, StringView name, const Color& color, float lineMarkSize);

        /// Places the plate beside the pointer inside @p bounds; rows that have no room are left out, the marks stay
        void Place(const Rect& bounds, float line, float fontSize, float pixelsPerUnit);

        /// The marks, ringed with @p ring, then the plate
        void Draw(IRenderer& renderer, float fontSize, const Color& ring);

        /// There is a value to read
        [[nodiscard]] bool IsShown() const {
            return _count > 0;
        }

        /// Empty when there was no room for a plate
        [[nodiscard]] const Rect& GetPlate() const {
            return _plate;
        }

        /// The lines of the plate: first the pointer's x with an empty name, then a name and a value for the cell and per series
        void ForEachLine(FunctionRef<void(StringView name, StringView value)> visit) const;

        /// The marked points in canvas units, with the colour of their series
        void ForEachMark(FunctionRef<void(Vec2, const Color&)> visit) const;

    private:
        /// A line of the plate and the mark of its series; the x of the pointer, the first one, and the cell have none (`markSize` 0)
        struct Row {
            UITextPainter namePainter;
            UITextPainter valuePainter;
            String name;
            String value;
            Rect nameArea;  ///< empty, like `valueArea`: the row is not on the plate
            Rect valueArea;
            Rect swatch;
            Vec2 mark;
            Color color;
            float markSize = 0.0f;
        };

        [[nodiscard]] Row& NextRow();

        Optional<Vec2> _pointer;
        Optional<Vec2> _madeFor;  ///< the pointer the rows were made for
        uint32_t _madeBuild = 0;
        UIChartMath::Mapping _mapping;
        UIChartMath::Ticks _yTicks;
        Vector<UniquePtr<Row>> _rows;  ///< never shrinks: a row keeps its painters
        size_t _count = 0;             ///< of `_rows` in use, the line of x included; 0: nothing to read
        Rect _plate;
        float _pixelsPerUnit = 1.0f;
    };

}  // namespace BECore
