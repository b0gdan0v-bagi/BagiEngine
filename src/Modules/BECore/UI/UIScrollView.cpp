#include "UIScrollView.h"

#include <BECore/Time/FrameWake.h>
#include <BECore/UI/UIGeometryBounds.h>
#include <BECore/UI/UIThemes.h>
#include <Generated/UIScrollView.gen.hpp>

namespace BECore {

    namespace {

        /// Content that sticks out by less than this is float noise of percent sizes, not something to scroll to
        constexpr float kFitTolerance = 0.01f;

    }  // namespace

    float UIScrollView::GetMaxOffset() const {
        const float excess = _contentExtent - _viewExtent;
        return excess > kFitTolerance ? excess : 0.0f;
    }

    void UIScrollView::ScrollTo(float offset, bool animated) {
        const float before = _model.GetOffset();
        if (animated) {
            _model.AnimateTo(offset);
        } else {
            _model.Jump(offset);
        }
        Present();
        if (_model.IsMoving() || _model.GetOffset() != before) {
            WakeMainLoop();  // no event asked for this frame
        }
    }

    void UIScrollView::BeginDrag() {
        _model.BeginDrag();
    }

    void UIScrollView::Drag(float delta) {
        _model.Drag(delta);
        Present();
    }

    void UIScrollView::EndDrag() {
        _model.EndDrag(GetSnapPoints());
        Present();
    }

    void UIScrollView::Wheel(float notches) {
        _model.Wheel(notches, GetSnapPoints());
        Present();
    }

    bool UIScrollView::Advance(float seconds) {
        const bool moving = _model.Advance(seconds);
        Present();
        return moving;
    }

    void UIScrollView::StopUserMotion() {
        _thumbHeld = false;
        if (_model.IsDragging() || _model.IsCoasting()) {
            _model.Stop();
        }
    }

    void UIScrollView::FinishGlide() {
        _model.FinishGlide();
        Present();
    }

    Pair<float, float> UIScrollView::MeasureThumb() const {
        const float track = _viewExtent - 2.0f * kThumbMargin;
        if (scrollBar == UIScrollBarMode::Never || GetMaxOffset() <= 0.0f || GetBarArea().IsEmpty() || track <= 0.0f) {
            return {0.0f, 0.0f};
        }
        const float share = track * (_viewExtent / _contentExtent);
        return {track, std::min(std::max(share, kMinThumbLength), track)};
    }

    Rect UIScrollView::GetThumbRect() const {
        const auto [track, length] = MeasureThumb();
        if (length <= 0.0f) {
            return {};
        }
        const Rect area = GetBarArea();
        // Past an end the thumb stays at it
        const float along = kThumbMargin + (track - length) * std::clamp(GetOffset() / GetMaxOffset(), 0.0f, 1.0f);
        return UIBounds::Bound(IsVertical() ? Rect{area.x + area.w - kThumbMargin - kThumbThickness, area.y + along, kThumbThickness, length}
                                            : Rect{area.x + along, area.y + area.h - kThumbMargin - kThumbThickness, length, kThumbThickness});
    }

    float UIScrollView::GetThumbOpacity() const {
        if (MeasureThumb().second <= 0.0f) {
            return 0.0f;
        }
        return scrollBar == UIScrollBarMode::Always ? 1.0f : _barOpacity;
    }

    bool UIScrollView::IsOnThumbStrip(float x, float y) const {
        if (GetThumbOpacity() <= 0.0f) {
            return false;
        }
        const Rect area = GetBarArea();
        const float left = IsVertical() ? area.x + area.w - kThumbStripWidth : area.x;
        const float top = IsVertical() ? area.y : area.y + area.h - kThumbStripWidth;
        return x >= std::max(left, area.x) && x < area.x + area.w && y >= std::max(top, area.y) && y < area.y + area.h;
    }

    void UIScrollView::BeginThumbDrag() {
        _model.Stop();
        _thumbStart = std::clamp(_model.GetOffset(), 0.0f, GetMaxOffset());
        _thumbHeld = true;
    }

    void UIScrollView::DragThumb(float along) {
        const auto [track, length] = MeasureThumb();
        if (_thumbHeld && track > length) {
            ScrollTo(_thumbStart + along * (GetMaxOffset() / (track - length)));
        }
    }

    void UIScrollView::EndThumbDrag() {
        if (!_thumbHeld) {
            return;
        }
        _thumbHeld = false;
        _stirred = true;  // the bar lingers from the release
        if (snap != UIScrollSnap::None) {
            // Let go as a drag with no speed, which goes to the nearest point
            _model.BeginDrag();
            EndDrag();
        }
    }

    Optional<double> UIScrollView::AdvanceBar(double now) {
        if (_stirred || _thumbHeld || _model.IsMoving() || _model.IsDragging()) {
            _stirredAt = now;
        }
        _stirred = false;
        if (scrollBar != UIScrollBarMode::Auto) {
            return {};
        }
        _barOpacity = 0.0f;
        if (!_stirredAt || GetMaxOffset() <= 0.0f || rect.IsEmpty()) {
            return {};
        }
        const double idle = now - *_stirredAt;
        if (idle < kThumbLingerSeconds) {
            _barOpacity = 1.0f;
            // The pointer that holds the thumb brings its own frames
            return _thumbHeld ? Optional<double>{} : Optional<double>{*_stirredAt + kThumbLingerSeconds};
        }
        const double faded = (idle - kThumbLingerSeconds) / kThumbFadeSeconds;
        if (faded >= 1.0) {
            _stirredAt.reset();
            return {};
        }
        _barOpacity = static_cast<float>(1.0 - faded);
        return now;
    }

    void UIScrollView::DrawOverlay(IRenderer& renderer) {
        const float shown = GetThumbOpacity();
        const Rect thumb = GetThumbRect();
        if (shown <= 0.0f || thumb.IsEmpty()) {
            return;
        }
        DrawPart(renderer, thumb, WithAlpha(thumbColor.a > 0 ? Color(thumbColor) : kThumbFallback, shown), UIPartShape::Round);
    }

    void UIScrollView::ApplyTheme(UIThemes& themes) {
        UIElement::ApplyTheme(themes);
        themes.Resolve(thumbColor);
    }

    void UIScrollView::BringItemToStart(size_t index, bool animated) {
        if (index >= children.size() || !children[index]->active.visible || rect.IsEmpty()) {
            return;
        }
        const Rect& item = children[index]->rect;
        const float shown = IsVertical() ? item.y - rect.y : item.x - rect.x;
        ScrollTo(shown + _shownOffset - GetLeadingPadding(), animated);
    }

    float UIScrollView::GetLeadingPadding() const {
        const float leading = layout != UILayoutKind::Stack ? 0.0f : (IsVertical() ? active.stack.padding.top : active.stack.padding.left);
        return UIBounds::Bound(leading);
    }

    void UIScrollView::PlaceContent(Span<UIElement* const> visibleChildren) {
        Measure(visibleChildren);
        // The children have no laid-out descendants yet: those are placed from the shifted rects
        for (UIElement* child : visibleChildren) {
            const Rect& placed = child->rect;
            child->rect = UIBounds::Bound(IsVertical() ? Rect{placed.x, placed.y - _shownOffset, placed.w, placed.h} : Rect{placed.x - _shownOffset, placed.y, placed.w, placed.h});
        }
    }

    void UIScrollView::Measure(Span<UIElement* const> visibleChildren) {
        _contentExtent = MeasureContentExtent(visibleChildren);
        _viewExtent = IsVertical() ? rect.h : rect.w;
        _model.SetExtents(GetMaxOffset(), _viewExtent);

        _snapPoints.clear();
        if (snap != UIScrollSnap::None) {
            AppendSnapPoints(visibleChildren, _snapPoints);
        }
    }

    float UIScrollView::MeasureContentExtent(Span<UIElement* const> visibleChildren) const {
        const float start = IsVertical() ? rect.y : rect.x;
        float farEdge = start;
        for (const UIElement* child : visibleChildren) {
            farEdge = std::max(farEdge, IsVertical() ? child->rect.y + child->rect.h : child->rect.x + child->rect.w);
        }
        const float trailing = layout != UILayoutKind::Stack ? 0.0f : (IsVertical() ? active.stack.padding.bottom : active.stack.padding.right);
        return std::max(UIBounds::Bound(farEdge - start + UIBounds::Bound(trailing)), 0.0f);
    }

    void UIScrollView::AppendSnapPoints(Span<UIElement* const> visibleChildren, Vector<float>& points) const {
        const float start = IsVertical() ? rect.y : rect.x;
        const float leading = GetLeadingPadding();
        for (const UIElement* child : visibleChildren) {
            const float childStart = (IsVertical() ? child->rect.y : child->rect.x) - start;
            const float childLength = IsVertical() ? child->rect.h : child->rect.w;
            points.push_back(UIBounds::Bound(snap == UIScrollSnap::Start ? childStart - leading : childStart + (childLength - _viewExtent) * 0.5f));
        }
    }

    void UIScrollView::Present() {
        const float offset = _model.GetOffset();
        const float delta = _shownOffset - offset;
        _shownOffset = offset;
        if (delta == 0.0f) {
            return;
        }
        _stirred = true;
        MoveContent(delta);
    }

    void UIScrollView::MoveContent(float delta) {
        for (const auto& child : GetShownChildren()) {
            ShiftSubtree(*child, IsVertical() ? 0.0f : delta, IsVertical() ? delta : 0.0f);
        }
    }

    void UIScrollView::ShiftSubtree(UIElement& element, float deltaX, float deltaY) {
        if (element.rect != Rect{}) {
            element.rect = UIBounds::Bound(Rect{element.rect.x + deltaX, element.rect.y + deltaY, element.rect.w, element.rect.h});
        }
        for (const auto& child : element.GetShownChildren()) {
            ShiftSubtree(*child, deltaX, deltaY);
        }
    }

    void UIScrollView::ResetScroll() {
        _thumbHeld = false;
        _model.Jump(0.0f);
        Present();
        _stirred = false;
        _stirredAt.reset();
        _barOpacity = 0.0f;
    }

}  // namespace BECore
