#pragma once

#include <BECore/Math/Color.h>
#include <BECore/Math/Rect.h>
#include <BECore/Math/Vec2.h>
#include <BECore/Types/Types.h>
#include <BECore/UI/UIChartData.h>
#include <BECore/UI/UIChartMath.h>
#include <cstdint>

namespace BECore {

    class IRenderer;

    /**
     * @brief The heat map of a chart: the cells of a grid as filled rects, and the bar of its colour scale.
     *
     * A value is cut into kLevels colours from the low one to the high one, and neighbours of one level in a row are one rect: flat rects are what the software renderer draws
     * cheaply. Edges are snapped to output pixels and a rect reaches a hair past its own, so that neighbours leave neither seam nor overlap, also in a renderer that cuts a rect down to
     * whole pixels. Only cells on the plot are walked, and they are cut to it.
     * Cells smaller than an output pixel are merged into blocks of at least one, aligned to the grid so that a pan does not regroup them, that show the mean of their set cells.
     * The colours are applied at the draw. Once built for a grid of one size, building it again allocates nothing, whatever the view and the values.
     */
    class UIChartHeatmap {
    public:
        static constexpr uint32_t kLevels = 64;

        /// Where the output pixels lie: how many there are in a canvas unit, and the pixel canvas 0 is at, as its fraction and its whole part
        struct Pixels {
            float perUnit = 1.0f;
            Vec2 phase;
            Vec2 whole;

            [[nodiscard]] bool operator==(const Pixels&) const = default;
        };

        struct Cell {
            Rect area;  ///< canvas units
            uint8_t level = 0;
        };

        struct Index {
            uint32_t column = 0;
            uint32_t row = 0;
        };

        /**
         * The values the two ends of the scale stand for: each fixed end that is a finite number, else that end of the set cells. Empty when neither gives a value.
         * Two fixed ends the wrong way round are swapped; one fixed end that all cells lie beyond makes a scale of its value alone.
         */
        [[nodiscard]] static Optional<UIChartMath::Range> ResolveScale(Span<const float> cells, Optional<double> fixedMin, Optional<double> fixedMax);

        /// A value outside the scale takes the level of its end; on a scale of one value all take the lowest
        [[nodiscard]] static uint8_t Level(double value, const UIChartMath::Range& scale);
        [[nodiscard]] static Color LevelColor(uint8_t level, const Color& low, const Color& high);

        /// The cell over the data point, its own however small it is drawn; empty outside the area and with no grid
        [[nodiscard]] static Optional<Index> FindCell(const UIChartGrid& grid, double x, double y);

        void Clear();

        /// The rects of the cells that @p map puts on its plot
        void Build(const UIChartGrid& grid, const UIChartMath::Mapping& map, const Pixels& pixels, const UIChartMath::Range& scale);

        /// The levels of the scale stacked in @p bar, the lowest at the bottom
        void BuildBar(const Rect& bar, const Pixels& pixels);

        void Draw(IRenderer& renderer, const Color& low, const Color& high) const;
        void DrawBar(IRenderer& renderer, const Color& low, const Color& high) const;

        [[nodiscard]] Span<const Cell> GetCells() const {
            return {_cells.data(), _cells.size()};
        }

        [[nodiscard]] Span<const Cell> GetBar() const {
            return {_bar.data(), _bar.size()};
        }

    private:
        Vector<Cell> _cells;
        Vector<Cell> _bar;
        Vector<float> _edges;  ///< scratch of a build: where the blocks of columns meet, in the whole pixels they are snapped to
    };

}  // namespace BECore
