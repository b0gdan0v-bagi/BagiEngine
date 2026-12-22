#include "UIScrollView.h"

#include <BECore/UI/UIGeometryBounds.h>
#include <Generated/UIScrollView.gen.hpp>

namespace BECore {

    namespace {

        /// Content that sticks out by less than this is float noise of percent sizes, not something to scroll to
        constexpr float kFitTolerance = 0.01f;

        /// Moves every laid-out rect of the subtree; a rect the layout cleared (a hidden element, a closed popup) stays cleared
        void Shift(UIElement& element, float deltaX, float deltaY) {
            if (element.rect != Rect{}) {
                element.rect = UIBounds::Bound(Rect{element.rect.x + deltaX, element.rect.y + deltaY, element.rect.w, element.rect.h});
            }
            for (const auto& child : element.children) {
                Shift(*child, deltaX, deltaY);
            }
        }

    }  // namespace

    float UIScrollView::GetMaxOffset() const {
        const float excess = _contentExtent - _viewExtent;
        return excess > kFitTolerance ? excess : 0.0f;
    }

    void UIScrollView::ScrollTo(float offset) {
        SetOffset(std::clamp(UIBounds::Bound(offset), 0.0f, GetMaxOffset()));
    }

    void UIScrollView::ScrollToItem(size_t index) {
        if (index >= children.size() || !children[index]->active.visible || rect.IsEmpty()) {
            return;
        }
        const Rect& item = children[index]->rect;
        const float leading = layout != UILayoutKind::Stack ? 0.0f : (IsVertical() ? active.stack.padding.top : active.stack.padding.left);
        const float shown = IsVertical() ? item.y - rect.y : item.x - rect.x;
        ScrollTo(shown + _offset - UIBounds::Bound(leading));
    }

    void UIScrollView::PlaceContent(Span<UIElement* const> visibleChildren) {
        Measure(visibleChildren);
        // The children have no laid-out descendants yet: those are placed from the shifted rects
        for (UIElement* child : visibleChildren) {
            const Rect& placed = child->rect;
            child->rect = UIBounds::Bound(IsVertical() ? Rect{placed.x, placed.y - _offset, placed.w, placed.h} : Rect{placed.x - _offset, placed.y, placed.w, placed.h});
        }
    }

    void UIScrollView::Measure(Span<UIElement* const> visibleChildren) {
        const float start = IsVertical() ? rect.y : rect.x;
        float farEdge = start;
        for (const UIElement* child : visibleChildren) {
            farEdge = std::max(farEdge, IsVertical() ? child->rect.y + child->rect.h : child->rect.x + child->rect.w);
        }
        const float trailing = layout != UILayoutKind::Stack ? 0.0f : (IsVertical() ? active.stack.padding.bottom : active.stack.padding.right);
        _contentExtent = std::max(UIBounds::Bound(farEdge - start + UIBounds::Bound(trailing)), 0.0f);
        _viewExtent = IsVertical() ? rect.h : rect.w;
    }

    void UIScrollView::SetOffset(float offset) {
        const float delta = _offset - offset;
        _offset = offset;
        if (delta == 0.0f) {
            return;
        }
        for (const auto& child : children) {
            Shift(*child, IsVertical() ? 0.0f : delta, IsVertical() ? delta : 0.0f);
        }
    }

}  // namespace BECore
