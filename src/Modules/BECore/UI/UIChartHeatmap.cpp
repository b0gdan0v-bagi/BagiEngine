#include "UIChartHeatmap.h"

#include <BECore/Animation/Lerp.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/UI/UIGeometryBounds.h>
#include <cmath>

namespace BECore {

    namespace {

        /// The blocks of cells along one axis of a grid that the shown range touches
        struct Blocks {
            uint32_t size = 1;  ///< cells in a block
            uint32_t first = 0;
            uint32_t end = 0;  ///< past the last one
        };

        /// Blocks of at least one of the @p plotPixels that @p shown is drawn in, for an axis of @p cells cells from @p min to @p max
        Blocks BlocksOf(double min, double max, uint32_t cells, const UIChartMath::Range& shown, double plotPixels) {
            const double cell = (max - min) / cells;
            const double cellPixels = cell / (shown.max - shown.min) * plotPixels;
            const double low = (shown.min - min) / cell;
            const double high = (shown.max - min) / cell;
            if (!(cell > 0.0 && cellPixels > 0.0) || !std::isfinite(low) || !std::isfinite(high)) {
                return {};
            }
            const double count = cells;
            Blocks blocks;
            blocks.size = cellPixels >= 1.0 ? 1 : static_cast<uint32_t>(std::min(std::ceil(1.0 / cellPixels), count));
            blocks.first = static_cast<uint32_t>(std::floor(std::clamp(low, 0.0, count))) / blocks.size;
            blocks.end = (static_cast<uint32_t>(std::ceil(std::clamp(high, 0.0, count))) + blocks.size - 1) / blocks.size;
            return blocks;
        }

        /// The data value where block @p block of an axis begins
        double BlockStart(double min, double max, uint32_t cells, const Blocks& blocks, uint32_t block) {
            const uint32_t cell = std::min(block * blocks.size, cells);
            return min + (max - min) * cell / cells;
        }

        /// How far, in output pixels, a rect reaches past its edges: SDL's software renderer cuts x, y, w and h to whole pixels towards zero, and a whole one taken through canvas units and
        /// back can end a float's error short of it
        constexpr float kPastEdge = 1.0f / 256.0f;

        /// The edge between output pixels that is nearest to @p at, in whole output pixels from the fraction canvas 0 is at
        float Snap(float at, float perUnit, float phase) {
            return std::round(at * perUnit + phase);
        }

        /// @p edge pushed away from the zero of the output, which is @p whole pixels before that of the edges
        float PastEdge(float edge, float whole) {
            return edge + (edge + whole < 0.0f ? -kPastEdge : kPastEdge);
        }

        /// The rect in canvas units over the pixels between edges of Snap()
        Rect Between(float left, float top, float right, float bottom, const UIChartHeatmap::Pixels& pixels) {
            return {(PastEdge(left, pixels.whole.x) - pixels.phase.x) / pixels.perUnit, (PastEdge(top, pixels.whole.y) - pixels.phase.y) / pixels.perUnit, (right - left + kPastEdge) / pixels.perUnit,
                    (bottom - top + kPastEdge) / pixels.perUnit};
        }

        /// @p pixels with numbers an edge can be snapped by
        UIChartHeatmap::Pixels Usable(const UIChartHeatmap::Pixels& pixels) {
            const float perUnit = std::isfinite(pixels.perUnit) ? std::clamp(pixels.perUnit, UIBounds::kMinScale, UIBounds::kMaxScale) : 1.0f;
            const auto fraction = [](float at) { return std::isfinite(at) ? at - std::floor(at) : 0.0f; };
            const auto whole = [](float at) { return std::isfinite(at) ? std::floor(at) : 0.0f; };
            return {perUnit, {fraction(pixels.phase.x), fraction(pixels.phase.y)}, {whole(pixels.whole.x), whole(pixels.whole.y)}};
        }

        void DrawRects(IRenderer& renderer, const Vector<UIChartHeatmap::Cell>& rects, const Color& low, const Color& high) {
            Array<Color, UIChartHeatmap::kLevels> colors;
            for (uint32_t level = 0; level < UIChartHeatmap::kLevels; ++level) {
                colors[level] = UIChartHeatmap::LevelColor(static_cast<uint8_t>(level), low, high);
            }
            for (const UIChartHeatmap::Cell& cell : rects) {
                renderer.DrawFilledRect(cell.area.x, cell.area.y, cell.area.w, cell.area.h, colors[cell.level]);
            }
        }

    }  // namespace

    Optional<UIChartMath::Range> UIChartHeatmap::ResolveScale(Span<const float> cells, Optional<double> fixedMin, Optional<double> fixedMax) {
        const auto take = [](Optional<double> end) -> Optional<double> {
            if (!end || !std::isfinite(*end)) {
                return {};
            }
            return std::clamp(*end, -UIChartData::kMaxMagnitude, UIChartData::kMaxMagnitude);
        };
        const Optional<double> low = take(fixedMin);
        const Optional<double> high = take(fixedMax);
        if (low && high) {
            return UIChartMath::Range{std::min(*low, *high), std::max(*low, *high)};
        }
        double least = std::numeric_limits<double>::infinity();
        double most = -std::numeric_limits<double>::infinity();
        for (const float cell : cells) {
            if (std::isfinite(cell)) {
                least = std::min(least, static_cast<double>(cell));
                most = std::max(most, static_cast<double>(cell));
            }
        }
        if (least > most) {
            if (!low && !high) {
                return {};
            }
            const double only = low ? *low : *high;
            return UIChartMath::Range{only, only};
        }
        if (low) {
            return UIChartMath::Range{*low, std::max(most, *low)};
        }
        if (high) {
            return UIChartMath::Range{std::min(least, *high), *high};
        }
        return UIChartMath::Range{least, most};
    }

    uint8_t UIChartHeatmap::Level(double value, const UIChartMath::Range& scale) {
        if (!(scale.max > scale.min)) {
            return 0;
        }
        const double at = (value - scale.min) / (scale.max - scale.min) * kLevels;
        if (!(at > 0.0)) {
            return 0;
        }
        return static_cast<uint8_t>(std::min(at, static_cast<double>(kLevels - 1)));
    }

    Color UIChartHeatmap::LevelColor(uint8_t level, const Color& low, const Color& high) {
        return Lerp(low, high, static_cast<float>(level) / static_cast<float>(kLevels - 1));
    }

    Optional<UIChartHeatmap::Index> UIChartHeatmap::FindCell(const UIChartGrid& grid, double x, double y) {
        if (grid.columns == 0 || grid.rows == 0) {
            return {};
        }
        const UIChartArea& area = grid.area;
        const double across = (x - area.x0) / (area.x1 - area.x0);
        const double up = (y - area.y0) / (area.y1 - area.y0);
        if (!(across >= 0.0 && across <= 1.0 && up >= 0.0 && up <= 1.0)) {
            return {};
        }
        // The far edge of the area belongs to the last cell
        return Index{std::min(static_cast<uint32_t>(across * grid.columns), grid.columns - 1), std::min(static_cast<uint32_t>(up * grid.rows), grid.rows - 1)};
    }

    void UIChartHeatmap::Clear() {
        _cells.clear();
        _bar.clear();
    }

    void UIChartHeatmap::Build(const UIChartGrid& grid, const UIChartMath::Mapping& map, const Pixels& given, const UIChartMath::Range& scale) {
        _cells.clear();
        const Rect& plot = map.plot;
        if (grid.columns == 0 || grid.rows == 0 || grid.cells.size() < size_t{grid.columns} * grid.rows || !(plot.w > 0.0f && plot.h > 0.0f)) {
            return;
        }
        const Pixels pixels = Usable(given);
        const float perUnit = pixels.perUnit;
        const UIChartArea& area = grid.area;
        const Blocks across = BlocksOf(area.x0, area.x1, grid.columns, map.x, static_cast<double>(plot.w) * perUnit);
        const Blocks up = BlocksOf(area.y0, area.y1, grid.rows, map.y, static_cast<double>(plot.h) * perUnit);
        if (across.end <= across.first || up.end <= up.first) {
            return;
        }
        // For any view and any values of a grid of this size, so that neither a zoom nor a new cell grows them again
        _cells.reserve(grid.cells.size());
        _edges.reserve(size_t{grid.columns} + 1);
        _edges.clear();
        for (uint32_t block = across.first; block <= across.end; ++block) {
            const float x = std::clamp(map.X(BlockStart(area.x0, area.x1, grid.columns, across, block)), plot.x, plot.x + plot.w);
            _edges.push_back(Snap(x, perUnit, pixels.phase.x));
        }
        const auto edgeOfRow = [&](uint32_t block) {
            const float y = std::clamp(map.Y(BlockStart(area.y0, area.y1, grid.rows, up, block)), plot.y, plot.y + plot.h);
            return Snap(y, perUnit, pixels.phase.y);
        };

        for (uint32_t row = up.first; row < up.end; ++row) {
            const float bottom = edgeOfRow(row);
            const float top = edgeOfRow(row + 1);
            if (!(bottom > top)) {
                continue;
            }
            const uint32_t firstRow = row * up.size;
            const uint32_t endRow = std::min(firstRow + up.size, grid.rows);
            uint32_t runStart = across.first;
            Optional<uint8_t> runLevel;
            for (uint32_t block = across.first; block <= across.end; ++block) {
                Optional<uint8_t> level;
                if (block < across.end) {
                    const uint32_t firstColumn = block * across.size;
                    const uint32_t endColumn = std::min(firstColumn + across.size, grid.columns);
                    double sum = 0.0;
                    uint32_t count = 0;
                    for (uint32_t cellRow = firstRow; cellRow < endRow; ++cellRow) {
                        for (uint32_t column = firstColumn; column < endColumn; ++column) {
                            const float value = grid.cells[size_t{cellRow} * grid.columns + column];
                            if (std::isfinite(value)) {
                                sum += value;
                                ++count;
                            }
                        }
                    }
                    if (count > 0) {
                        level = Level(sum / count, scale);
                    }
                }
                if (level == runLevel) {
                    continue;
                }
                if (runLevel) {
                    const float left = _edges[runStart - across.first];
                    const float right = _edges[block - across.first];
                    if (right > left) {
                        _cells.push_back({Between(left, top, right, bottom, pixels), *runLevel});
                    }
                }
                runStart = block;
                runLevel = level;
            }
        }
    }

    void UIChartHeatmap::BuildBar(const Rect& bar, const Pixels& given) {
        _bar.clear();
        if (!(bar.w > 0.0f && bar.h > 0.0f)) {
            return;
        }
        const Pixels pixels = Usable(given);
        const float perUnit = pixels.perUnit;
        const float left = Snap(bar.x, perUnit, pixels.phase.x);
        const float right = Snap(bar.x + bar.w, perUnit, pixels.phase.x);
        const auto edge = [&](uint32_t level) { return Snap(bar.y + bar.h - bar.h * static_cast<float>(level) / static_cast<float>(kLevels), perUnit, pixels.phase.y); };
        _bar.reserve(kLevels);
        for (uint32_t level = 0; level < kLevels; ++level) {
            const float bottom = edge(level);
            const float top = edge(level + 1);
            if (bottom > top && right > left) {
                _bar.push_back({Between(left, top, right, bottom, pixels), static_cast<uint8_t>(level)});
            }
        }
    }

    void UIChartHeatmap::Draw(IRenderer& renderer, const Color& low, const Color& high) const {
        if (!_cells.empty()) {
            DrawRects(renderer, _cells, low, high);
        }
    }

    void UIChartHeatmap::DrawBar(IRenderer& renderer, const Color& low, const Color& high) const {
        if (!_bar.empty()) {
            DrawRects(renderer, _bar, low, high);
        }
    }

}  // namespace BECore
