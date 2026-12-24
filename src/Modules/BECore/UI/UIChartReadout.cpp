#include "UIChartReadout.h"

#include <BECore/Renderer/IRenderer.h>
#include <BECore/UI/UIChartHeatmap.h>
#include <BECore/UI/UIGeometryBounds.h>
#include <BECore/UI/UITooltip.h>

namespace BECore {

    namespace UIChartText {

        namespace {

            /// Added to a measured text, so that the rounding of its draw cuts nothing off
            constexpr float kSlack = 1.0f;

        }  // namespace

        UITextParams Params(StringView text, float fontSize) {
            UITextParams params;
            params.text = text;
            params.fontSize = fontSize;
            params.wrap = false;
            params.literal = true;
            return params;
        }

        Vec2 Measure(UITextPainter& painter, StringView text, float fontSize, float pixelsPerUnit) {
            const Vec2 size = painter.Measure(Params(text, fontSize), UIBounds::kMaxExtent, pixelsPerUnit);
            return size.x > 0.0f ? Vec2{size.x + kSlack, size.y + kSlack} : Vec2{};
        }

    }  // namespace UIChartText

    namespace {

        // In lines of text
        constexpr float kPlatePadding = 0.3f;
        constexpr float kSwatchSize = 0.5f;
        constexpr float kSwatchGap = 0.25f;
        constexpr float kValueGap = 0.75f;
        /// Between the pointer and the plate, so that a finger does not cover it whole
        constexpr float kPointerGap = 0.75f;

        /// The place of a side of the plate of @p size: after the pointer unless that goes past @p end, then before it, and never out of the bounds
        float Beside(float after, float before, float size, float begin, float end, bool preferAfter) {
            float at = preferAfter ? after : before;
            if (preferAfter ? at + size > end : at < begin) {
                at = preferAfter ? before : after;
            }
            return std::clamp(at, begin, std::max(begin, end - size));
        }

    }  // namespace

    void UIChartReadout::Forget() {
        _pointer.reset();
        _madeFor.reset();
        _count = 0;
        _plate = {};
    }

    UIChartReadout::Row& UIChartReadout::NextRow() {
        while (_rows.size() <= _count) {
            _rows.push_back(MakeUnique<Row>());
        }
        Row& row = *_rows[_count++];
        row.nameArea = {};
        row.valueArea = {};
        row.swatch = {};
        row.markSize = 0.0f;
        return row;
    }

    bool UIChartReadout::Begin(uint32_t build, const UIChartMath::Mapping& mapping, const UIChartMath::Ticks& xTicks, const UIChartMath::Ticks& yTicks) {
        if (!_pointer || (_madeFor && *_madeFor == *_pointer && _madeBuild == build)) {
            return false;
        }
        _madeFor = _pointer;
        _madeBuild = build;
        _count = 0;
        _plate = {};
        const Rect& plot = mapping.plot;
        const Vec2 at = *_pointer;
        if (!(plot.w > 0.0f && plot.h > 0.0f && at.x >= plot.x && at.x <= plot.x + plot.w && at.y >= plot.y && at.y <= plot.y + plot.h)) {
            return false;
        }
        _mapping = mapping;
        _yTicks = yTicks;
        Row& header = NextRow();
        header.name.clear();
        UIChartMath::FormatValue(mapping.XAt(at.x), xTicks, header.value);
        return true;
    }

    void UIChartReadout::AddCell(const UIChartGrid& grid, StringView name, const UIChartMath::Ticks& ticks, const UIChartMath::Range& scale, const Color& low, const Color& high) {
        const Optional<UIChartHeatmap::Index> at = UIChartHeatmap::FindCell(grid, _mapping.XAt(_madeFor->x), _mapping.YAt(_madeFor->y));
        if (!at) {
            return;
        }
        const float value = grid.cells[size_t{at->row} * grid.columns + at->column];
        if (!std::isfinite(value)) {
            return;
        }
        Row& row = NextRow();
        row.name.assign(name.data(), name.size());
        UIChartMath::FormatValue(value, ticks, row.value);
        row.color = UIChartHeatmap::LevelColor(UIChartHeatmap::Level(value, scale), low, high);
    }

    void UIChartReadout::Add(const UIChartPoints& points, bool byDistance, StringView name, const Color& color, float lineMarkSize) {
        const Optional<size_t> found = byDistance ? UIChartMath::FindNearest(points, _mapping, *_madeFor) : UIChartMath::FindNearestX(points, _mapping, _madeFor->x);
        if (!found) {
            return;
        }
        const UIChartPoint& point = points[*found];
        Row& row = NextRow();
        row.name.assign(name.data(), name.size());
        UIChartMath::FormatValue(point.y, _yTicks, row.value);
        row.mark = {_mapping.X(point.x), _mapping.Y(point.y)};
        row.color = color;
        row.markSize = std::max(lineMarkSize, kMinMarkSize);
    }

    void UIChartReadout::Place(const Rect& bounds, float line, float fontSize, float pixelsPerUnit) {
        _pixelsPerUnit = pixelsPerUnit;
        if (_count <= 1) {
            _count = 0;  // the x alone says nothing
            return;
        }
        if (!(line > 0.0f)) {
            return;
        }
        const float padding = line * kPlatePadding;
        const float swatch = line * kSwatchSize;
        const float lead = swatch + line * kSwatchGap;
        const float valueGap = line * kValueGap;

        Row& header = *_rows[0];
        const float headerWidth = UIChartText::Measure(header.valuePainter, StringView(header.value), fontSize, pixelsPerUnit).x;
        float nameWidth = 0.0f;
        float valueWidth = 0.0f;
        for (size_t i = 1; i < _count; ++i) {
            Row& row = *_rows[i];
            nameWidth = std::max(nameWidth, UIChartText::Measure(row.namePainter, StringView(row.name), fontSize, pixelsPerUnit).x);
            valueWidth = std::max(valueWidth, UIChartText::Measure(row.valuePainter, StringView(row.value), fontSize, pixelsPerUnit).x);
        }

        // The names give way to a narrow chart, the numbers do not
        const float fixed = 2.0f * padding + lead + valueGap + valueWidth;
        nameWidth = std::min(nameWidth, bounds.w - fixed);
        const float width = std::max(fixed + nameWidth, 2.0f * padding + headerWidth);
        const float rowsRoom = std::floor((bounds.h - 2.0f * padding) / line) - 1.0f;
        if (nameWidth < 0.0f || width > bounds.w || !(rowsRoom >= 1.0f)) {
            return;
        }
        const size_t shown = std::min(_count - 1, static_cast<size_t>(std::min(rowsRoom, static_cast<float>(_count))));
        const float height = 2.0f * padding + line * static_cast<float>(shown + 1);

        const Vec2 at = *_madeFor;
        const float gap = line * kPointerGap;
        _plate = {Beside(at.x + gap, at.x - gap - width, width, bounds.x, bounds.x + bounds.w, true), Beside(at.y + gap, at.y - gap - height, height, bounds.y, bounds.y + bounds.h, false), width,
                  height};

        header.valueArea = {_plate.x + padding, _plate.y + padding, width - 2.0f * padding, line};
        for (size_t i = 1; i <= shown; ++i) {
            Row& row = *_rows[i];
            const float top = _plate.y + padding + line * static_cast<float>(i);
            row.swatch = {_plate.x + padding, top + (line - swatch) * 0.5f, swatch, swatch};
            row.nameArea = {_plate.x + padding + lead, top, nameWidth, line};
            row.valueArea = {_plate.x + width - padding - valueWidth, top, valueWidth, line};
        }
    }

    void UIChartReadout::Draw(IRenderer& renderer, float fontSize, const Color& ring) {
        const float edge = std::max(kMarkRing, 1.0f / _pixelsPerUnit);
        const auto square = [&renderer](Vec2 at, float size, const Color& color) { renderer.DrawFilledRect(at.x - size * 0.5f, at.y - size * 0.5f, size, size, color); };
        for (size_t i = 1; i < _count; ++i) {
            const Row& row = *_rows[i];
            if (row.markSize == 0.0f) {
                continue;
            }
            square(row.mark, row.markSize + 2.0f * edge, ring);
            square(row.mark, row.markSize, row.color);
        }
        if (_plate.IsEmpty()) {
            return;
        }
        renderer.DrawFilledRect(_plate.x, _plate.y, _plate.w, _plate.h, UITooltip::kPlateColor);
        const auto write = [&renderer, fontSize](UITextPainter& painter, StringView text, const Rect& area, TextAlign align) {
            if (area.IsEmpty() || text.empty()) {
                return;
            }
            UITextParams params = UIChartText::Params(text, fontSize);
            params.align = align;
            painter.Draw(renderer, params, area, UITooltip::kTextColor, UITooltip::kTextColor);
        };
        for (size_t i = 0; i < _count; ++i) {
            Row& row = *_rows[i];
            if (!row.swatch.IsEmpty()) {
                renderer.DrawFilledRect(row.swatch.x, row.swatch.y, row.swatch.w, row.swatch.h, row.color);
            }
            write(row.namePainter, StringView(row.name), row.nameArea, TextAlign::Left);
            write(row.valuePainter, StringView(row.value), row.valueArea, i == 0 ? TextAlign::Left : TextAlign::Right);
        }
    }

    void UIChartReadout::ForEachLine(FunctionRef<void(StringView name, StringView value)> visit) const {
        for (size_t i = 0; i < _count; ++i) {
            const Row& row = *_rows[i];
            if (!row.valueArea.IsEmpty()) {
                visit(StringView(row.name), StringView(row.value));
            }
        }
    }

    void UIChartReadout::ForEachMark(FunctionRef<void(Vec2, const Color&)> visit) const {
        for (size_t i = 1; i < _count; ++i) {
            if (_rows[i]->markSize != 0.0f) {
                visit(_rows[i]->mark, _rows[i]->color);
            }
        }
    }

}  // namespace BECore
