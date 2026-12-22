#include "UIScrollGesture.h"

#include <EASTL/algorithm.h>

namespace BECore {

    void UIScrollGesture::FindViews(const UICanvasLayout& layout, const UIElement& hit, Vector<IntrusivePtr<UIScrollView>>& views) {
        views.clear();
        _path.clear();
        if (!layout.root || !layout.root->FindPathTo(hit, _path)) {
            return;
        }
        // What is below a disabled element does not react, so neither does a view there
        size_t enabled = 0;
        while (enabled < _path.size() && !_path[enabled]->IsDisabled()) {
            ++enabled;
        }
        for (size_t i = _path.size(); i-- > 0;) {
            UIElement& element = *_path[i];
            if (i + 1 < _path.size() && element.HasPopupChildren()) {
                break;  // the hit is in this popup: nothing that holds the popup moves under the pointer
            }
            UIScrollView* view = element.AsScrollView();
            // A view whose content fits and stands still is no part of a gesture: a press on it stays an ordinary one
            if (view && i < enabled && view->TakesScroll() && (view->GetMaxOffset() > 0.0f || view->GetMotion().IsMoving())) {
                views.push_back(IntrusivePtr<UIScrollView>(view));
            }
        }
        _path.clear();
    }

    bool UIScrollGesture::Press(const UICanvasLayout& layout, const UIElement& hit, uint32_t which, Vec2 output) {
        FindViews(layout, hit, _chain);
        _dragged.Reset();
        _which = which;
        _last = output;
        _onThumb = false;
        _thumbMoved = false;
        bool stopped = false;
        _stamps.clear();
        for (const auto& view : _chain) {
            _stamps.push_back(view->recycleStamp);
            if (view->GetMotion().IsMoving()) {
                stopped = stopped || view->GetMotion().IsCoasting();
                view->BeginDrag();
            }
        }
        const auto [x, y] = layout.OutputToCanvas(output.x, output.y);
        // The outermost first: its bar is drawn over what the views in it show
        for (auto view = _chain.rbegin(); view != _chain.rend(); ++view) {
            if ((*view)->IsOnThumbStrip(x, y)) {
                _dragged = *view;
                _onThumb = true;
                _dragged->BeginThumbDrag();
                return true;
            }
        }
        return stopped;
    }

    void UIScrollGesture::DropRecycled() {
        for (size_t i = _chain.size(); i-- > 0;) {
            if (_chain[i]->recycleStamp == _stamps[i]) {
                continue;
            }
            if (_chain[i] == _dragged) {
                Cancel();
                return;
            }
            _chain.erase(_chain.begin() + i);
            _stamps.erase(_stamps.begin() + i);
        }
    }

    UIScrollMove UIScrollGesture::Move(const UICanvasLayout& layout, uint32_t which, Vec2 output, const UIElement* pressed) {
        DropRecycled();
        if (_chain.empty() || which != _which) {
            return UIScrollMove::None;
        }
        const float scale = layout.GetResolved().transform.scale;
        const float dx = output.x - _last.x;
        const float dy = output.y - _last.y;
        if (_dragged) {
            if (!_dragged->TakesScroll()) {
                Cancel();
                return UIScrollMove::Dragged;
            }
            if (_onThumb) {
                // From where it was taken, so a pointer that goes past an end of the track and back finds the thumb under it
                _dragged->DragThumb((_dragged->scrollAxis == UIScrollAxis::Vertical ? dy : dx) / scale);
                return std::exchange(_thumbMoved, true) ? UIScrollMove::Dragged : UIScrollMove::Started;
            }
            // The content follows the finger, so the offset goes the other way
            _dragged->Drag(-(_dragged->scrollAxis == UIScrollAxis::Vertical ? dy : dx) / scale);
            _last = output;
            return UIScrollMove::Dragged;
        }

        const float slop = kSlop * layout.GetContext().pixelDensity;
        if (std::max(std::abs(dx), std::abs(dy)) <= slop) {
            return UIScrollMove::None;
        }
        const bool horizontal = std::abs(dx) > std::abs(dy);
        const UIScrollAxis axis = horizontal ? UIScrollAxis::Horizontal : UIScrollAxis::Vertical;
        if (!pressed || !pressed->ClaimsDrag(horizontal)) {
            for (const auto& view : _chain) {
                if (view->scrollAxis == axis && view->GetMaxOffset() > 0.0f && view->TakesScroll()) {
                    _dragged = view;
                    break;
                }
            }
        }
        if (!_dragged) {
            LetGo();  // the gesture is the element's, or nobody's
            return UIScrollMove::None;
        }
        for (const auto& view : _chain) {
            if (view != _dragged) {
                view->EndDrag();
            }
        }
        _dragged->BeginDrag();
        const float along = horizontal ? dx : dy;
        _dragged->Drag(-(along - std::copysign(slop, along)) / scale);
        _last = output;
        return UIScrollMove::Started;
    }

    void UIScrollGesture::Release(uint32_t which) {
        if (which == _which) {
            LetGo();
        }
    }

    void UIScrollGesture::LetGo() {
        if (_onThumb) {
            _dragged->EndThumbDrag();
            _onThumb = false;
        }
        for (const auto& view : _chain) {
            view->EndDrag();
        }
        _chain.clear();
        _dragged.Reset();
    }

    bool UIScrollGesture::HoldsViewThat(FunctionRef<bool(const UIElement&)> test) const {
        return (_dragged && test(*_dragged)) || eastl::any_of(_chain.begin(), _chain.end(), [&test](const auto& view) { return test(*view); });
    }

    void UIScrollGesture::Cancel() {
        for (const auto& view : _chain) {
            view->StopUserMotion();
        }
        _chain.clear();
        _dragged.Reset();
        _onThumb = false;
    }

    UIScrollView* UIScrollGesture::Wheel(const UICanvasLayout& layout, const UIElement& hit, float dx, float dy) {
        if (_dragged) {
            return nullptr;
        }
        FindViews(layout, hit, _wheelChain);
        UIScrollView* moved = nullptr;
        const auto turn = [this, &moved](UIScrollAxis axis, float notches) {
            for (const auto& view : _wheelChain) {
                if (view->scrollAxis == axis && view->GetMotion().CanWheel(notches)) {
                    view->Wheel(notches);
                    moved = view.Get();
                    return;
                }
            }
        };
        if (dx != 0.0f) {
            turn(UIScrollAxis::Horizontal, dx);
        }
        if (dy != 0.0f) {
            // A wheel has one direction: it goes sideways only where there is no page to turn down
            const bool hasPage = std::any_of(_wheelChain.begin(), _wheelChain.end(), [](const auto& view) { return view->scrollAxis == UIScrollAxis::Vertical && view->GetMaxOffset() > 0.0f; });
            if (hasPage) {
                turn(UIScrollAxis::Vertical, -dy);
            } else if (dx == 0.0f) {
                turn(UIScrollAxis::Horizontal, -dy);
            }
        }
        _wheelChain.clear();
        return moved;
    }

}  // namespace BECore
