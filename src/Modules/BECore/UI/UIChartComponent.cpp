#include "UIChartComponent.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/UI/UIElement.h>
#include <BECore/UI/UIGeometryBounds.h>
#include <BECore/UI/UIThemes.h>
#include <Generated/UIChartComponent.gen.hpp>
#include <cmath>

namespace BECore {

    namespace {

        /// The length of an axis an interval between two ticks is wished to take, in UI units
        constexpr float kXTickSpacing = 100.0f;
        constexpr float kYTickSpacing = 60.0f;

        constexpr float kAxisAlpha = 0.6f;
        constexpr float kGridAlpha = 0.15f;

        /// The corners a line keeps in a pixel column, and the columns it has beyond those of the plot (what lies left and right of it)
        constexpr size_t kCornersPerColumn = 4;
        constexpr size_t kOutsideColumns = 3;

        /// A segment is a strip with a ramp on each side, or without them on a renderer that pays for every triangle
        constexpr size_t kRampedVertices = 8;
        constexpr size_t kRampedIndices = 18;
        constexpr size_t kQuadVertices = 4;
        constexpr size_t kQuadIndices = 6;

        float LineWidth(float width) {
            return width > 0.0f ? std::min(width, UIChartComponent::kMaxWidth) : 0.0f;  // NaN is 0
        }

        bool DrawsLine(UIChartMode mode) {
            return mode != UIChartMode::Points;
        }

        bool DrawsMarks(UIChartMode mode) {
            return mode != UIChartMode::Line;
        }

        void AppendQuadIndices(Vector<int>& indices, int first) {
            for (const int corner : {0, 1, 2, 0, 2, 3}) {
                indices.push_back(first + corner);
            }
        }

    }  // namespace

    Color UIChartComponent::GetPaletteColor(size_t position) {
        static constexpr Color kPalette[] = {{80, 160, 255, 255},  {255, 150, 60, 255}, {90, 200, 110, 255}, {235, 90, 90, 255},
                                             {170, 130, 240, 255}, {230, 205, 70, 255}, {70, 200, 210, 255}, {240, 130, 190, 255}};
        return kPalette[position % std::size(kPalette)];
    }

    UIChartComponent::Ranges UIChartComponent::ResolveRanges() const {
        const UIChartData& data = CoreManager::GetUIChartData();
        UIChartMath::Extent extent;
        const size_t count = std::min(series.size(), kMaxShownSeries);
        for (size_t i = 0; i < count; ++i) {
            extent.Add(data.Read(series[i].data));
        }
        return {UIChartMath::ResolveRange(extent.x, xMin, xMax), UIChartMath::ResolveRange(extent.y, yMin, yMax)};
    }

    void UIChartComponent::ApplyTheme(UIThemes& themes) {
        themes.Resolve(axisColor);
        themes.Resolve(gridColor);
        for (UIChartSeries& entry : series) {
            themes.Resolve(entry.color);
        }
    }

    void UIChartComponent::OnRecycled(UIElement& /*owner*/) {
        _built = false;
    }

    bool UIChartComponent::IsCurrent(const Rect& area, float pixelsPerUnit, GeometryDetail detail) const {
        if (!_built || _inputs.area != area || _inputs.pixelsPerUnit != pixelsPerUnit || _inputs.detail != detail || _inputs.grid != grid) {
            return false;
        }
        if (_inputs.xMin != xMin || _inputs.xMax != xMax || _inputs.yMin != yMin || _inputs.yMax != yMax || _inputs.series != series) {
            return false;
        }
        const UIChartData& data = CoreManager::GetUIChartData();
        for (size_t i = 0; i < _versions.size(); ++i) {
            if (data.GetSeriesVersion(series[i].data) != _versions[i]) {
                return false;
            }
        }
        return true;
    }

    void UIChartComponent::Remember(const Rect& area, float pixelsPerUnit, GeometryDetail detail) {
        _built = true;
        _inputs.area = area;
        _inputs.pixelsPerUnit = pixelsPerUnit;
        _inputs.detail = detail;
        _inputs.grid = grid;
        _inputs.xMin = xMin;
        _inputs.xMax = xMax;
        _inputs.yMin = yMin;
        _inputs.yMax = yMax;
        // New points alone leave the list as it was: it is not copied again
        if (_inputs.series != series) {
            _inputs.series = series;
        }
        const UIChartData& data = CoreManager::GetUIChartData();
        _versions.resize(std::min(series.size(), kMaxShownSeries));
        for (size_t i = 0; i < _versions.size(); ++i) {
            _versions[i] = data.GetSeriesVersion(series[i].data);
        }
    }

    Rect UIChartComponent::LayOut(const Rect& area) {
        return area;
    }

    void UIChartComponent::Build(const Rect& area, float pixelsPerUnit, GeometryDetail detail) {
        ++_buildCount;
        const Ranges ranges = ResolveRanges();
        _mapping = {LayOut(area), ranges.x, ranges.y};
        BuildGrid(pixelsPerUnit);
        BuildSeries(pixelsPerUnit, detail);
    }

    void UIChartComponent::BuildGrid(float pixelsPerUnit) {
        _gridLines.clear();
        _axes.clear();
        const Rect& plot = _mapping.plot;
        if (!(plot.w > 0.0f && plot.h > 0.0f)) {
            return;
        }
        const float thickness = std::max(kAxisThickness, 1.0f / pixelsPerUnit);
        const float half = thickness * 0.5f;
        if (grid) {
            const UIChartMath::Ticks across = UIChartMath::MakeTicks(_mapping.x, plot.w, kXTickSpacing);
            const UIChartMath::Ticks up = UIChartMath::MakeTicks(_mapping.y, plot.h, kYTickSpacing);
            _gridLines.reserve(2 * (UIChartMath::kMaxTickIntervals + 1));
            for (uint32_t i = 0; i < across.count; ++i) {
                _gridLines.push_back({_mapping.X(across.Value(i)) - half, plot.y, thickness, plot.h});
            }
            for (uint32_t i = 0; i < up.count; ++i) {
                _gridLines.push_back({plot.x, _mapping.Y(up.Value(i)) - half, plot.w, thickness});
            }
        }
        _axes.push_back({plot.x - half, plot.y, thickness, plot.h});
        _axes.push_back({plot.x, plot.y + plot.h - half, plot.w, thickness});
    }

    void UIChartComponent::BuildSeries(float pixelsPerUnit, GeometryDetail detail) {
        _vertices.clear();
        _indices.clear();
        const Rect& plot = _mapping.plot;
        if (!(plot.w > 0.0f && plot.h > 0.0f)) {
            return;
        }
        const UIChartData& data = CoreManager::GetUIChartData();
        const size_t count = _versions.size();
        const size_t columns = static_cast<size_t>(std::clamp(plot.w * pixelsPerUnit, 0.0f, static_cast<float>(UIChartMath::kMaxPixels))) + kOutsideColumns;
        const size_t segmentVertices = detail == GeometryDetail::Full ? kRampedVertices : kQuadVertices;
        const size_t segmentIndices = detail == GeometryDetail::Full ? kRampedIndices : kQuadIndices;

        // Room for the most these series can give is taken at once, so that a series that slides without growing never asks for more
        size_t cornerBound = 0;
        size_t markBound = 0;
        size_t vertexBound = 0;
        size_t indexBound = 0;
        for (size_t i = 0; i < count; ++i) {
            const size_t size = data.Read(series[i].data).size();
            const size_t corners = DrawsLine(series[i].mode) ? std::min(size, kCornersPerColumn * columns) : 0;
            const size_t marks = DrawsMarks(series[i].mode) ? size : 0;
            cornerBound = std::max(cornerBound, corners);
            markBound = std::max(markBound, marks);
            vertexBound += corners * segmentVertices + marks * kQuadVertices;
            indexBound += corners * segmentIndices + marks * kQuadIndices;
        }
        _corners.reserve(cornerBound);
        _segments.reserve(cornerBound);
        _marks.reserve(markBound);
        _vertices.reserve(vertexBound);
        _indices.reserve(indexBound);

        for (size_t i = 0; i < count; ++i) {
            const UIChartSeries& entry = series[i];
            const float width = LineWidth(entry.width);
            const UIChartPoints points = data.Read(entry.data);
            if (width == 0.0f || points.empty()) {
                continue;
            }
            const Color color = entry.color.a > 0 ? Color(entry.color) : GetPaletteColor(i);
            if (DrawsLine(entry.mode)) {
                UIChartMath::ReduceLine(points, _mapping, pixelsPerUnit, _corners);
                UIChartMath::ClipLine(_corners, plot, _segments);
                AppendLine(width, color, pixelsPerUnit, detail);
            }
            if (DrawsMarks(entry.mode)) {
                UIChartMath::ReducePoints(points, _mapping, pixelsPerUnit, _cells, _marks);
                AppendMarks(width, color);
            }
        }
    }

    void UIChartComponent::AppendLine(float width, const Color& color, float pixelsPerUnit, GeometryDetail detail) {
        const float half = width * 0.5f;
        const float ramp = 1.0f / pixelsPerUnit;
        const float inner = std::max(0.0f, half - ramp * 0.5f);
        const float outer = half + ramp * 0.5f;
        const Color clear{color.r, color.g, color.b, 0};

        for (const UIChartMath::Segment& segment : _segments) {
            const Vec2 delta = segment.b - segment.a;
            const float length = std::sqrt(delta.x * delta.x + delta.y * delta.y);
            if (!(length > 0.0f)) {
                continue;
            }
            const Vec2 along = delta * (1.0f / length);
            const Vec2 side{-along.y, along.x};
            // Past both ends by half the width, so that two segments at an angle leave no notch between them
            const Vec2 ends[] = {segment.a - along * half, segment.b + along * half};
            const int first = static_cast<int>(_vertices.size());
            const auto append = [&](const Vec2& at, float offset, const Color& fill) {
                const Vec2 moved = at + side * offset;
                _vertices.push_back({moved.x, moved.y, fill});
            };

            if (detail == GeometryDetail::Full) {
                for (const Vec2& end : ends) {
                    append(end, -outer, clear);
                    append(end, -inner, color);
                    append(end, inner, color);
                    append(end, outer, clear);
                }
                constexpr int kAcross = static_cast<int>(kRampedVertices) / 2;
                for (int strip = first; strip < first + kAcross - 1; ++strip) {
                    for (const int corner : {0, 1, kAcross + 1, 0, kAcross + 1, kAcross}) {
                        _indices.push_back(strip + corner);
                    }
                }
            } else {
                append(ends[0], -half, color);
                append(ends[0], half, color);
                append(ends[1], half, color);
                append(ends[1], -half, color);
                AppendQuadIndices(_indices, first);
            }
        }
    }

    void UIChartComponent::AppendMarks(float width, const Color& color) {
        const float half = width * kMarkWidths * 0.5f;
        for (const Vec2& at : _marks) {
            const int first = static_cast<int>(_vertices.size());
            _vertices.push_back({at.x - half, at.y - half, color});
            _vertices.push_back({at.x + half, at.y - half, color});
            _vertices.push_back({at.x + half, at.y + half, color});
            _vertices.push_back({at.x - half, at.y + half, color});
            AppendQuadIndices(_indices, first);
        }
    }

    void UIChartComponent::DrawSelf(IRenderer& renderer, UIElement& owner) {
        const Rect area = UIBounds::Bound(owner.rect);
        if (!(area.w > 0.0f && area.h > 0.0f)) {
            return;
        }
        const float scale = renderer.GetViewTransform().scale;
        const float pixelsPerUnit = std::isfinite(scale) ? std::clamp(scale, UIBounds::kMinScale, UIBounds::kMaxScale) : 1.0f;
        const GeometryDetail detail = renderer.GetGeometryDetail();
        if (!IsCurrent(area, pixelsPerUnit, detail)) {
            Remember(area, pixelsPerUnit, detail);
            Build(area, pixelsPerUnit, detail);
        }

        const Color gridFill = gridColor.a > 0 ? Color(gridColor) : WithAlpha(kWhite, kGridAlpha);
        for (const Rect& line : _gridLines) {
            renderer.DrawFilledRect(line.x, line.y, line.w, line.h, gridFill);
        }
        const Color axisFill = axisColor.a > 0 ? Color(axisColor) : WithAlpha(kWhite, kAxisAlpha);
        for (const Rect& line : _axes) {
            renderer.DrawFilledRect(line.x, line.y, line.w, line.h, axisFill);
        }
        if (!_indices.empty()) {
            renderer.DrawGeometry(nullptr, _vertices, _indices, 0.0f, 0.0f);
        }
    }

}  // namespace BECore
