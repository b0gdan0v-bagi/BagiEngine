#include "UIChartComponent.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/MainWindow/IMainWindow.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/UI/UIElement.h>
#include <BECore/UI/UIEnvironment.h>
#include <BECore/UI/UIGeometryBounds.h>
#include <BECore/UI/UIScrollGesture.h>
#include <BECore/UI/UIThemes.h>
#include <BECore/UI/UITooltip.h>
#include <Generated/UIChartComponent.gen.hpp>
#include <cmath>

namespace BECore {

    namespace {

        /// The length of an axis an interval between two ticks is wished to take, in font sizes, so that the numbers have room
        constexpr float kXTickSpacing = 4.5f;
        constexpr float kYTickSpacing = 2.5f;

        /// The line measured for the height of the texts
        constexpr StringView kProbeText = "0";
        /// The least plot that texts may leave, in lines of text; what would take more of it is left out
        constexpr float kMinPlotWidth = 3.0f;
        constexpr float kMinPlotHeight = 2.0f;
        /// In lines of text: between the plot and the numbers, and the parts of an entry of the legend
        constexpr float kTickGap = 0.5f;
        constexpr float kSwatchSize = 0.5f;
        constexpr float kSwatchGap = 0.25f;
        constexpr float kEntryGap = 1.0f;

        constexpr float kAxisAlpha = 0.6f;
        constexpr float kGridAlpha = 0.15f;
        /// The most of each side of a bare plot the ink of its series takes, so that a tiny element still has a plot
        constexpr float kMaxReachShare = 0.25f;

        /// The bar of the colour scale, in lines of text: between the plot and it, its width, between it and its numbers
        constexpr float kScaleGap = 0.5f;
        constexpr float kScaleWidth = 0.75f;
        constexpr float kScaleTextGap = 0.25f;
        /// Of a heat map whose colours are not set
        constexpr Color kLowColor{20, 40, 110, 255};
        constexpr Color kHighColor{255, 240, 150, 255};

        /// The most notches one turn of the wheel counts as
        constexpr double kMaxNotches = 16.0;
        /// The reset mark: its distance from the corner in UI units, and the cross on it in sizes of the mark
        constexpr float kResetMargin = 4.0f;
        constexpr float kResetArm = 0.3f;
        constexpr float kResetStroke = 0.12f;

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

        bool Contains(const Rect& rect, Vec2 at, float reach = 0.0f) {
            return !rect.IsEmpty() && rect.ContainsClosed(at, reach);
        }

        /// The part of a pixel an offset of the view moves the pixels by; 0 for one that is no number
        float Fraction(float value) {
            return std::isfinite(value) ? value - std::floor(value) : 0.0f;
        }

        /// Pixels per unit as a draw can divide by them
        float BoundedScale(float scale) {
            return std::isfinite(scale) ? std::clamp(scale, UIBounds::kMinScale, UIBounds::kMaxScale) : 1.0f;
        }

        /// The colour of @p series at @p position in the list: its own, else the palette's
        Color SeriesColor(const UIChartSeries& series, size_t position) {
            return series.color.a > 0 ? Color(series.color) : UIChartComponent::GetPaletteColor(position);
        }

        double Notches(float turn) {
            return std::isfinite(turn) ? std::clamp(static_cast<double>(turn), -kMaxNotches, kMaxNotches) : 0.0;
        }

    }  // namespace

    Color UIChartComponent::GetPaletteColor(size_t position) {
        static constexpr Color kPalette[] = {{80, 160, 255, 255},  {255, 150, 60, 255}, {90, 200, 110, 255}, {235, 90, 90, 255},
                                             {170, 130, 240, 255}, {230, 205, 70, 255}, {70, 200, 210, 255}, {240, 130, 190, 255}};
        return kPalette[position % std::size(kPalette)];
    }

    UIChartComponent::Ranges UIChartComponent::ResolveRanges() const {
        Ranges ranges = ResolveAutomatic();
        if (HasData()) {
            // An axis `zoom` stopped naming since the last draw still holds a range
            if (MovesX()) {
                ranges.x = _view.Show(UIChartAxis::X, ranges.x);
            }
            if (MovesY()) {
                ranges.y = _view.Show(UIChartAxis::Y, ranges.y);
            }
        }
        return ranges;
    }

    UIChartComponent::Ranges UIChartComponent::ResolveAutomatic() const {
        const UIChartData& data = CoreManager::GetUIChartData();
        UIChartMath::Extent extent;
        for (size_t i = 0; i < ShownSeries(); ++i) {
            extent.Add(data.Read(series[i].data));
        }
        if (const UIChartGrid shown = ReadHeatmap(); shown.columns > 0) {
            extent.Add(shown.area);
        }
        return {UIChartMath::ResolveRange(extent.x, xMin, xMax), UIChartMath::ResolveRange(extent.y, yMin, yMax)};
    }

    UIChartGrid UIChartComponent::ReadHeatmap() const {
        return heatmap.Empty() ? UIChartGrid{} : CoreManager::GetUIChartData().ReadGrid(heatmap);
    }

    bool UIChartComponent::HasData() const {
        if (ReadHeatmap().columns > 0) {
            return true;
        }
        const UIChartData& data = CoreManager::GetUIChartData();
        for (size_t i = 0; i < ShownSeries(); ++i) {
            if (!data.Read(series[i].data).empty()) {
                return true;
            }
        }
        return false;
    }

    bool UIChartComponent::IsOnPlot(Vec2 at) const {
        return Contains(_mapping.plot, at);
    }

    void UIChartComponent::DropStaleView() {
        if (!_view.IsMoved()) {
            return;
        }
        const bool data = HasData();
        if (!data || !MovesX()) {
            _view.Follow(UIChartAxis::X);
        }
        if (!data || !MovesY()) {
            _view.Follow(UIChartAxis::Y);
        }
    }

    StringView UIChartComponent::GetSeriesName(size_t index) {
        const UIChartSeries& entry = series[index];
        // The name of the data is shown as it is, braces included
        return entry.label.empty() ? entry.data.ToStringView() : LabelAt(kFirstLegendLabel + index).painter.GetDisplayText(StringView(entry.label));
    }

    void UIChartComponent::ApplyTheme(UIThemes& themes) {
        themes.Resolve(axisColor);
        themes.Resolve(gridColor);
        themes.Resolve(textColor);
        themes.Resolve(lowColor);
        themes.Resolve(highColor);
        for (UIChartSeries& entry : series) {
            themes.Resolve(entry.color);
        }
    }

    void UIChartComponent::OnRecycled(UIElement& /*owner*/) {
        _built = false;
        _readout.Forget();
        _view.Reset();
        _drag.reset();
        _resetMark = {};
    }

    void UIChartComponent::OnPointerOver(UIElement& /*owner*/, float x, float y) {
        _readout.MoveTo({x, y});
    }

    void UIChartComponent::OnPointerOut(UIElement& /*owner*/) {
        _readout.Forget();
    }

    bool UIChartComponent::TakesPointer() const {
        return readout;
    }

    bool UIChartComponent::MakesInteractive() const {
        return zoom != UIChartZoom::None;
    }

    bool UIChartComponent::ClaimsDrag(const UIElement& owner, bool horizontal) const {
        return _drag && !owner.IsDisabled() && (horizontal ? MovesX() : MovesY());
    }

    void UIChartComponent::OnPress(UIElement& owner, float x, float y) {
        _drag.reset();
        if (owner.IsDisabled()) {
            return;
        }
        const Vec2 at{x, y};
        if (_view.IsMoved() && Contains(_resetMark, at, kResetReach)) {
            _view.Reset();
            return;
        }
        if ((MovesX() || MovesY()) && IsOnPlot(at)) {
            _drag = Drag{at};
        }
    }

    void UIChartComponent::OnDrag(UIElement& owner, float x, float y) {
        if (!_drag || owner.IsDisabled()) {
            return;
        }
        float dx = x - _drag->last.x;
        float dy = y - _drag->last.y;
        if (!_drag->moving) {
            // The distance and the unit of the scroll views, so that a page that takes a drag of the other direction has taken it before the view would move
            const float density = CoreManager::GetUIEnvironment().GetPixelDensity(CoreManager::GetMainWindow().Get());
            const float slop = UIScrollGesture::kSlop * density / _inputs.frame.pixelsPerUnit;
            if (!(MovesX() && std::abs(dx) > slop) && !(MovesY() && std::abs(dy) > slop)) {
                return;
            }
            _drag->moving = true;
            dx = std::copysign(std::max(std::abs(dx) - slop, 0.0f), dx);
            dy = std::copysign(std::max(std::abs(dy) - slop, 0.0f), dy);
        }
        _drag->last = {x, y};
        const Rect& plot = _mapping.plot;
        if (!(plot.w > 0.0f && plot.h > 0.0f) || !HasData()) {
            return;
        }
        // The data follow the pointer, so the range goes the other way; data y grows upwards
        const Ranges automatic = ResolveAutomatic();
        if (MovesX()) {
            _view.Pan(UIChartAxis::X, automatic.x, -dx / plot.w);
        }
        if (MovesY()) {
            _view.Pan(UIChartAxis::Y, automatic.y, dy / plot.h);
        }
    }

    bool UIChartComponent::OnWheel(UIElement& owner, float x, float y, float dx, float dy) {
        if (owner.IsDisabled() || !IsOnPlot({x, y})) {
            return false;
        }
        const double zoomNotches = MovesX() || MovesY() ? Notches(dy) : 0.0;
        const double panNotches = MovesX() ? Notches(dx) : 0.0;
        if (zoomNotches == 0.0 && panNotches == 0.0) {
            return false;
        }
        if (HasData()) {
            const Ranges automatic = ResolveAutomatic();
            const Rect& plot = _mapping.plot;
            const double factor = std::pow(kZoomPerNotch, zoomNotches);
            if (MovesX()) {
                _view.Zoom(UIChartAxis::X, automatic.x, (x - plot.x) / plot.w, factor);
                _view.Pan(UIChartAxis::X, automatic.x, panNotches * kPanPerNotch);
            }
            if (MovesY()) {
                _view.Zoom(UIChartAxis::Y, automatic.y, (plot.y + plot.h - y) / plot.h, factor);
            }
        }
        return true;
    }

    Optional<UIChartMath::Range> UIChartComponent::ResolveScale() const {
        const UIChartGrid shown = ReadHeatmap();
        return shown.columns > 0 ? UIChartHeatmap::ResolveScale(shown.cells, valueMin, valueMax) : Optional<UIChartMath::Range>();
    }

    Optional<UIChartPoint> UIChartComponent::ReadPointer(FunctionRef<void(UIChartHeatmap::Index, float)> cell, FunctionRef<void(size_t, const UIChartPoint&)> point) const {
        const Optional<Vec2>& at = _readout.GetPointer();
        if (!readout || !at || !IsOnPlot(*at)) {
            return {};
        }
        const UIChartPoint under{_mapping.XAt(at->x), _mapping.YAt(at->y)};
        const UIChartGrid shown = ReadHeatmap();
        if (const Optional<UIChartHeatmap::Index> found = UIChartHeatmap::FindCell(shown, under.x, under.y)) {
            const float value = shown.cells[size_t{found->row} * shown.columns + found->column];
            if (std::isfinite(value)) {
                cell(*found, value);
            }
        }
        const UIChartData& data = CoreManager::GetUIChartData();
        for (size_t i = 0; i < ShownSeries(); ++i) {
            const UIChartSeries& entry = series[i];
            if (LineWidth(entry.width) == 0.0f) {
                continue;
            }
            const UIChartPoints points = data.Read(entry.data);
            const Optional<size_t> found = entry.mode == UIChartMode::Points ? UIChartMath::FindNearest(points, _mapping, *at) : UIChartMath::FindNearestX(points, _mapping, at->x);
            if (found) {
                point(i, points[*found]);
            }
        }
        return under;
    }

    void UIChartComponent::UpdateReadout(const Frame& frame) {
        if (!_readout.Begin(_buildCount, _mapping, _xTicks, _yTicks)) {
            return;
        }
        // Off the plot Begin() has answered false already, so what is read here is all there is
        static_cast<void>(ReadPointer(
            [this](UIChartHeatmap::Index /*at*/, float value) {
                if (_scale) {
                    _readout.AddCell(value, heatmap.ToStringView(), _scaleTicks, *_scale, LowColor(), HighColor());
                }
            },
            [this](size_t index, const UIChartPoint& found) {
                const UIChartSeries& entry = series[index];
                _readout.Add(found, StringView(_labels[kFirstLegendLabel + index]->shown), SeriesColor(entry, index), LineWidth(entry.width) * kMarkWidths);
            }));
        _readout.Place(frame.area, _lineHeight, frame.fontSize, frame.pixelsPerUnit);
    }

    Color UIChartComponent::LowColor() const {
        return lowColor.a > 0 ? Color(lowColor) : kLowColor;
    }

    Color UIChartComponent::HighColor() const {
        return highColor.a > 0 ? Color(highColor) : kHighColor;
    }

    size_t UIChartComponent::ShownSeries() const {
        return std::min(series.size(), kMaxShownSeries);
    }

    void UIChartComponent::ForEachText(FunctionRef<void(UIChartTextRole, StringView, const Rect&)> visit) const {
        for (size_t i = 0; i < _labelCount; ++i) {
            const Label& label = *_labels[i];
            if (!label.area.IsEmpty()) {
                visit(label.role, StringView(label.shown), label.area);
            }
        }
    }

    UIChartComponent::Label& UIChartComponent::LabelAt(size_t index) {
        while (_labels.size() <= index) {
            _labels.push_back(MakeUnique<Label>());
        }
        return *_labels[index];
    }

    UIChartComponent::Label& UIChartComponent::NextLabel(UIChartTextRole role) {
        Label& label = LabelAt(_labelCount++);
        label.role = role;
        label.area = {};
        return label;
    }

    bool UIChartComponent::Show(Label& label, StringView shown) {
        if (StringView(label.shown) == shown) {
            return false;
        }
        label.shown.assign(shown.data(), shown.size());
        return true;
    }

    bool UIChartComponent::RefreshTexts() {
        const auto expand = [this](size_t index, const String& source) {
            Label& label = LabelAt(index);
            return Show(label, label.painter.GetDisplayText(StringView(source)));
        };
        bool changed = expand(0, xTitle);
        changed |= expand(1, yTitle);
        for (size_t i = 0; i < ShownSeries(); ++i) {
            changed |= Show(LabelAt(kFirstLegendLabel + i), GetSeriesName(i));
        }
        return changed;
    }

    bool UIChartComponent::IsCurrent(const Frame& frame) const {
        if (!_built || _inputs.frame != frame || _inputs.axes != axes || _inputs.grid != grid || _inputs.legend != legend || _inputs.viewRevision != _view.GetRevision()) {
            return false;
        }
        if (_inputs.xMin != xMin || _inputs.xMax != xMax || _inputs.yMin != yMin || _inputs.yMax != yMax || _inputs.series != series) {
            return false;
        }
        if (_inputs.heatmap != heatmap || _inputs.lowColor != lowColor || _inputs.highColor != highColor || _inputs.valueMin != valueMin || _inputs.valueMax != valueMax) {
            return false;
        }
        const UIChartData& data = CoreManager::GetUIChartData();
        if (data.GetGridVersion(heatmap) != _inputs.gridVersion) {
            return false;
        }
        for (size_t i = 0; i < _versions.size(); ++i) {
            if (data.GetSeriesVersion(series[i].data) != _versions[i]) {
                return false;
            }
        }
        return true;
    }

    void UIChartComponent::Remember(const Frame& frame) {
        _built = true;
        _inputs.frame = frame;
        _inputs.axes = axes;
        _inputs.grid = grid;
        _inputs.legend = legend;
        _inputs.viewRevision = _view.GetRevision();
        _inputs.xMin = xMin;
        _inputs.xMax = xMax;
        _inputs.yMin = yMin;
        _inputs.yMax = yMax;
        // New points alone leave the list as it was: it is not copied again
        if (_inputs.series != series) {
            _inputs.series = series;
        }
        _inputs.heatmap = heatmap;
        _inputs.lowColor = lowColor;
        _inputs.highColor = highColor;
        _inputs.valueMin = valueMin;
        _inputs.valueMax = valueMax;
        const UIChartData& data = CoreManager::GetUIChartData();
        _inputs.gridVersion = data.GetGridVersion(heatmap);
        _versions.resize(ShownSeries());
        for (size_t i = 0; i < _versions.size(); ++i) {
            _versions[i] = data.GetSeriesVersion(series[i].data);
        }
    }

    float UIChartComponent::LayOutLegend(const Frame& frame, size_t maxRows, float line) {
        const Rect& area = frame.area;
        const float swatch = line * kSwatchSize;
        const float lead = swatch + line * kSwatchGap;
        float x = area.x;
        size_t row = 0;
        size_t rows = 0;
        for (size_t i = 0; i < _versions.size(); ++i) {
            Label& label = *_labels[kFirstLegendLabel + i];
            if (!legend || label.shown.empty()) {
                continue;
            }
            const float measured = UIChartText::Measure(label.painter, StringView(label.shown), frame.fontSize, frame.pixelsPerUnit).x;
            const float width = std::min(measured, area.w - lead);
            // A name cut to less than a line's height of text says nothing
            if (measured <= 0.0f || width < std::min(measured, line)) {
                continue;
            }
            if (x > area.x && x + lead + width > area.x + area.w) {
                ++row;
                x = area.x;
            }
            if (row >= maxRows) {
                break;
            }
            const float top = area.y + static_cast<float>(row) * line;
            _swatches.push_back({{x, top + (line - swatch) * 0.5f, swatch, swatch}, SeriesColor(series[i], i)});
            label.area = {x + lead, top, width, line};
            x += lead + width + line * kEntryGap;
            rows = row + 1;
        }
        return static_cast<float>(rows) * line;
    }

    float UIChartComponent::SeriesReach(float pixelsPerUnit) const {
        float reach = 0.0f;
        for (size_t i = 0; i < ShownSeries(); ++i) {
            const float width = LineWidth(series[i].width);
            if (width == 0.0f) {
                continue;
            }
            // A line has half a pixel of ramp outside its width, as AppendLine draws it
            const float line = DrawsLine(series[i].mode) ? (width + 1.0f / pixelsPerUnit) * 0.5f : 0.0f;
            const float mark = DrawsMarks(series[i].mode) ? width * kMarkWidths * 0.5f : 0.0f;
            reach = std::max({reach, line, mark});
        }
        return reach;
    }

    void UIChartComponent::LayOutYTicks(const Frame& frame, float line) {
        const size_t first = _labelCount;
        float widest = 0.0f;
        for (uint32_t i = 0; i < _yTicks.count; ++i) {
            Label& label = NextLabel(UIChartTextRole::YTick);
            UIChartMath::FormatTick(_yTicks, i, label.shown);
            const float width = UIChartText::Measure(label.painter, StringView(label.shown), frame.fontSize, frame.pixelsPerUnit).x;
            label.area = {0.0f, 0.0f, width, line};
            widest = std::max(widest, width);
        }
        Rect& plot = _mapping.plot;
        const float taken = widest + line * kTickGap;
        if (widest <= 0.0f || plot.w - taken < line * kMinPlotWidth) {
            _labelCount = first;
            return;
        }
        plot.x += taken;
        plot.w -= taken;

        const Rect& area = frame.area;
        const float right = plot.x - line * kTickGap;
        float above = area.y + area.h;  // the top of the number placed last: the values grow upwards
        for (uint32_t i = 0; i < _yTicks.count; ++i) {
            Label& label = *_labels[first + i];
            const float top = std::clamp(_mapping.Y(_yTicks.Value(i)) - line * 0.5f, area.y, std::max(area.y, area.y + area.h - line));
            if (top + line > above) {
                label.area = {};
                continue;
            }
            label.area = {right - label.area.w, top, label.area.w, line};
            above = top;
        }
    }

    void UIChartComponent::LayOutXTicks(const Frame& frame, float line, float top) {
        const Rect& area = frame.area;
        float edge = area.x;  // where the next number may begin
        for (uint32_t i = 0; i < _xTicks.count; ++i) {
            Label& label = NextLabel(UIChartTextRole::XTick);
            UIChartMath::FormatTick(_xTicks, i, label.shown);
            const float width = UIChartText::Measure(label.painter, StringView(label.shown), frame.fontSize, frame.pixelsPerUnit).x;
            if (width <= 0.0f || width > area.w) {
                continue;
            }
            const float left = std::clamp(_mapping.X(_xTicks.Value(i)) - width * 0.5f, area.x, area.x + area.w - width);
            if (left < edge) {
                continue;
            }
            label.area = {left, top, width, line};
            edge = left + width + line * kTickGap;
        }
    }

    bool UIChartComponent::LayOutScale(float fontSize, float pixelsPerUnit, float line) {
        const size_t first = _labelCount;
        Label* numbers[2] = {};  // of the upper end, then of the lower one
        float widest = 0.0f;
        if (_scale) {
            for (size_t i = 0; i < std::size(numbers); ++i) {
                Label& label = NextLabel(i == 0 ? UIChartTextRole::ScaleMax : UIChartTextRole::ScaleMin);
                UIChartMath::FormatValue(i == 0 ? _scale->max : _scale->min, _scaleTicks, label.shown);
                const float width = UIChartText::Measure(label.painter, StringView(label.shown), fontSize, pixelsPerUnit).x;
                label.area = {0.0f, 0.0f, width, line};
                widest = std::max(widest, width);
                numbers[i] = &label;
            }
        }
        Rect& plot = _mapping.plot;
        const float gap = line * kScaleGap;
        const float width = line * kScaleWidth;
        const float taken = gap + width + (widest > 0.0f ? line * kScaleTextGap + widest : 0.0f);
        // The two numbers stand at the ends of the bar, one over the other
        if (plot.w - taken < line * kMinPlotWidth || plot.h < line * static_cast<float>(std::size(numbers))) {
            _labelCount = first;
            return false;
        }
        plot.w -= taken;
        _scaleBar = {plot.x + plot.w + gap, plot.y, width, plot.h};
        if (_scale) {
            const float left = _scaleBar.x + width + line * kScaleTextGap;
            numbers[0]->area = {left, plot.y, numbers[0]->area.w, line};
            numbers[1]->area = {left, plot.y + plot.h - line, numbers[1]->area.w, line};
        }
        return true;
    }

    void UIChartComponent::LayOut(const Frame& frame, const Ranges& ranges, bool hasGrid) {
        const Rect& area = frame.area;
        const float line = UIChartText::Measure(_probe, kProbeText, frame.fontSize, frame.pixelsPerUnit).y;  // 0 with no font: then there is no text
        const size_t names = _versions.size();
        _lineHeight = line;
        _labelCount = kFirstLegendLabel + names;
        for (size_t i = 0; i < _labelCount; ++i) {
            Label& label = LabelAt(i);
            label.area = {};
            label.role = i == 0 ? UIChartTextRole::XTitle : (i == 1 ? UIChartTextRole::YTitle : UIChartTextRole::Legend);
        }
        _swatches.clear();
        _scaleBar = {};
        _mapping = {area, ranges.x, ranges.y};

        // The height goes to the numbers first, then to the legend, then to the titles
        const float minHeight = line * kMinPlotHeight;
        const bool wide = area.w >= line * kMinPlotWidth;
        float spare = area.h - minHeight;
        const auto take = [&spare](bool wanted, float height) {
            if (!wanted || height > spare) {
                return 0.0f;
            }
            spare -= height;
            return height;
        };
        const bool text = line > 0.0f && wide;
        const bool axisText = axes && text;
        const float xRow = take(axisText, line * (1.0f + kTickGap));
        const float overhang = take(axisText, line * 0.5f);  // the top number of the y axis sticks out of the plot by half
        const size_t rows = text && spare >= line ? static_cast<size_t>(spare / line) : 0;
        const float legendHeight = rows > 0 ? LayOutLegend(frame, rows, line) : 0.0f;
        spare -= legendHeight;
        const float xTitleRow = take(xRow > 0.0f && !_labels[0]->shown.empty(), line);
        const float yTitleRow = take(axisText && !_labels[1]->shown.empty(), line);

        Rect& plot = _mapping.plot;
        plot.y += legendHeight + yTitleRow + overhang;
        plot.h -= legendHeight + yTitleRow + overhang + xRow + xTitleRow;
        if (!axes) {
            const float reach = SeriesReach(frame.pixelsPerUnit);
            const Vec2 inset{std::min(reach, plot.w * kMaxReachShare), std::min(reach, plot.h * kMaxReachShare)};
            plot = {plot.x + inset.x, plot.y + inset.y, plot.w - 2.0f * inset.x, plot.h - 2.0f * inset.y};
        }
        _yTicks = UIChartMath::MakeTicks(ranges.y, plot.h, frame.fontSize * kYTickSpacing);
        if (overhang > 0.0f) {
            LayOutYTicks(frame, line);
        }
        bool scaleShown = false;
        if (hasGrid) {
            _scaleTicks = UIChartMath::MakeTicks(UIChartMath::ResolveRange(_scale, {}, {}), plot.h, frame.fontSize * kYTickSpacing);
            scaleShown = legend && text && LayOutScale(frame.fontSize, frame.pixelsPerUnit, line);
        }
        if (xRow > 0.0f && !scaleShown) {
            // Half of the last number goes past the end of the axis
            plot.w -= std::clamp(plot.w - line * kMinPlotWidth, 0.0f, line);
        }
        _xTicks = UIChartMath::MakeTicks(ranges.x, plot.w, frame.fontSize * kXTickSpacing);
        if (xRow > 0.0f) {
            LayOutXTicks(frame, line, plot.y + plot.h + line * kTickGap);
        }

        if (xTitleRow > 0.0f) {
            _labels[0]->area = {plot.x, area.y + area.h - line, plot.w, line};
        }
        if (yTitleRow > 0.0f) {
            _labels[1]->area = {area.x, area.y + legendHeight, area.w, line};
        }
    }

    void UIChartComponent::Build(const Frame& frame) {
        ++_buildCount;
        const UIChartGrid shown = ReadHeatmap();
        _scale = ResolveScale();
        LayOut(frame, ResolveRanges(), shown.columns > 0);
        BuildGrid(frame.pixelsPerUnit);
        BuildHeatmap(frame, shown);
        BuildSeries(frame.pixelsPerUnit, frame.detail);
        BuildResetMark();
    }

    void UIChartComponent::BuildResetMark() {
        _resetMark = {};
        _resetVertices.clear();
        _resetIndices.clear();
        const Rect& plot = _mapping.plot;
        constexpr float kRoom = kResetSize + 2.0f * kResetMargin;
        if (!_view.IsMoved() || plot.w < kRoom || plot.h < kRoom) {
            return;
        }
        _resetMark = {plot.x + plot.w - kResetMargin - kResetSize, plot.y + kResetMargin, kResetSize, kResetSize};

        const Vec2 centre{_resetMark.x + kResetSize * 0.5f, _resetMark.y + kResetSize * 0.5f};
        const float arm = kResetSize * kResetArm;
        const float half = kResetSize * kResetStroke * 0.5f;
        for (const float slope : {1.0f, -1.0f}) {
            const Vec2 reach{arm, arm * slope};
            const Vec2 side = Vec2{-slope, 1.0f} * (half / std::sqrt(2.0f));
            const int first = static_cast<int>(_resetVertices.size());
            for (const Vec2& corner : {centre - reach - side, centre - reach + side, centre + reach + side, centre + reach - side}) {
                _resetVertices.push_back({corner.x, corner.y, UITooltip::kTextColor});
            }
            AppendQuadIndices(_resetIndices, first);
        }
    }

    void UIChartComponent::BuildGrid(float pixelsPerUnit) {
        _gridLines.clear();
        _axes.clear();
        const Rect& plot = _mapping.plot;
        if (!axes || !(plot.w > 0.0f && plot.h > 0.0f)) {
            return;
        }
        const float thickness = std::max(kAxisThickness, 1.0f / pixelsPerUnit);
        const float half = thickness * 0.5f;
        if (grid) {
            _gridLines.reserve(2 * (UIChartMath::kMaxTickIntervals + 1));
            for (uint32_t i = 0; i < _xTicks.count; ++i) {
                _gridLines.push_back({_mapping.X(_xTicks.Value(i)) - half, plot.y, thickness, plot.h});
            }
            for (uint32_t i = 0; i < _yTicks.count; ++i) {
                _gridLines.push_back({plot.x, _mapping.Y(_yTicks.Value(i)) - half, plot.w, thickness});
            }
        }
        _axes.push_back({plot.x - half, plot.y, thickness, plot.h});
        _axes.push_back({plot.x, plot.y + plot.h - half, plot.w, thickness});
    }

    void UIChartComponent::BuildHeatmap(const Frame& frame, const UIChartGrid& shown) {
        const UIChartHeatmap::Pixels pixels{frame.heatmapPerUnit, frame.phase, frame.whole};
        _heatmap.Clear();
        if (_scale) {
            _heatmap.Build(shown, _mapping, pixels, *_scale);
        }
        _heatmap.BuildBar(_scaleBar, pixels);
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
            const Color color = SeriesColor(entry, i);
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

    void UIChartComponent::DrawTexts(IRenderer& renderer, float fontSize) {
        for (const Swatch& swatch : _swatches) {
            renderer.DrawFilledRect(swatch.area.x, swatch.area.y, swatch.area.w, swatch.area.h, swatch.color);
        }
        const Color fill = textColor.a > 0 ? Color(textColor) : kWhite;
        for (size_t i = 0; i < _labelCount; ++i) {
            Label& label = *_labels[i];
            if (label.area.IsEmpty()) {
                continue;
            }
            UITextParams params = UIChartText::Params(StringView(label.shown), fontSize);
            params.align = label.role == UIChartTextRole::XTitle ? TextAlign::Center : TextAlign::Left;
            label.painter.Draw(renderer, params, label.area, fill, fill);
        }
    }

    void UIChartComponent::DrawSelf(IRenderer& renderer, UIElement& owner) {
        const Rect area = UIBounds::Bound(owner.rect);
        if (!(area.w > 0.0f && area.h > 0.0f)) {
            return;
        }
        Frame frame;
        frame.area = area;
        frame.pixelsPerUnit = BoundedScale(renderer.GetViewTransform().RestScale());
        frame.detail = renderer.GetGeometryDetail();
        frame.fontSize = UITextPainter::EffectiveFontSize(UIBounds::Bound(owner.active.fontSize));
        if (!heatmap.Empty()) {
            const ViewTransform& view = renderer.GetViewTransform();
            frame.heatmapPerUnit = BoundedScale(view.scale);
            frame.phase = {Fraction(view.offsetX), Fraction(view.offsetY)};
            frame.whole = {std::floor(view.offsetX), std::floor(view.offsetY)};
        }
        DropStaleView();
        const bool textsChanged = RefreshTexts();
        if (textsChanged || !IsCurrent(frame)) {
            Remember(frame);
            Build(frame);
        }

        const Color gridFill = gridColor.a > 0 ? Color(gridColor) : WithAlpha(kWhite, kGridAlpha);
        for (const Rect& line : _gridLines) {
            renderer.DrawFilledRect(line.x, line.y, line.w, line.h, gridFill);
        }
        _heatmap.Draw(renderer, LowColor(), HighColor());
        const Color axisFill = axisColor.a > 0 ? Color(axisColor) : WithAlpha(kWhite, kAxisAlpha);
        for (const Rect& line : _axes) {
            renderer.DrawFilledRect(line.x, line.y, line.w, line.h, axisFill);
        }
        if (!_indices.empty()) {
            renderer.DrawGeometry(nullptr, _vertices, _indices, 0.0f, 0.0f);
        }
        _heatmap.DrawBar(renderer, LowColor(), HighColor());
        DrawTexts(renderer, frame.fontSize);
        if (!_resetMark.IsEmpty()) {
            renderer.DrawFilledRect(_resetMark.x, _resetMark.y, _resetMark.w, _resetMark.h, UITooltip::kPlateColor);
            renderer.DrawGeometry(nullptr, _resetVertices, _resetIndices, 0.0f, 0.0f);
        }
        if (!readout) {
            _readout.Forget();
            return;
        }
        UpdateReadout(frame);
        _readout.Draw(renderer, frame.fontSize, textColor.a > 0 ? Color(textColor) : kWhite);
    }

}  // namespace BECore
