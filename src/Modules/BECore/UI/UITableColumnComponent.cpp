#include "UITableColumnComponent.h"

#include <BECore/UI/UIChoice.h>
#include <BECore/UI/UIDropdown.h>
#include <BECore/UI/UIElement.h>
#include <BECore/UI/UIGeometryBounds.h>
#include <BECore/UI/UIStateLook.h>
#include <Events/InputEvents.h>
#include <Generated/UITableColumnComponent.gen.hpp>

namespace BECore {

    void UITableColumnComponent::Connect(PoolString sortAction, PoolString sortBind) {
        _sortAction = sortAction;
        _sortBind = sortBind;
        if (sortKey != _descendingKey) {
            _descendingKey = sortKey;
            _descending = sortKey.Empty() ? PoolString{} : PoolString::Intern(Format("-{}", sortKey.ToStringView()));
        }
    }

    UITableSort UITableColumnComponent::GetSort() const {
        const StringView sorted = UIChoice::GetBoundValue(_sortBind);
        if (sorted.empty() || _descendingKey.Empty()) {
            return UITableSort::None;
        }
        if (sorted == _descendingKey.ToStringView()) {
            return UITableSort::Ascending;
        }
        return sorted == _descending.ToStringView() ? UITableSort::Descending : UITableSort::None;
    }

    void UITableColumnComponent::DrawSelf(IRenderer& renderer, UIElement& owner) {
        const UITableSort sort = GetSort();
        if (sort == UITableSort::None) {
            return;
        }
        // Where and how a dropdown draws its arrow
        const Rect arrow = UIDropdown::GetHeaderParts(owner.rect).arrow;
        if (arrow.IsEmpty()) {
            return;
        }
        const Color accent = owner.GetStateAccent();
        const Color color = owner.IsDisabled() ? WithAlpha(accent, kDisabledAlpha) : accent;
        for (const Rect& strip : UIDropdown::GetArrowStrips(arrow, sort == UITableSort::Ascending)) {
            renderer.DrawFilledRect(strip.x, strip.y, strip.w, strip.h, color);
        }
    }

    void UITableColumnComponent::SetWidth(Optional<float> width) {
        if (width) {
            width = std::max(UIBounds::Bound(*width), 0.0f);
        }
        if (width != _width) {
            _width = width;
            ++_widthRevision;
        }
    }

    void UITableColumnComponent::OnPress(UIElement& owner, float x, float /*y*/) {
        // Half of the cell at most, so a narrow column still takes the click that sorts it
        const float strip = std::min(kResizeStripWidth, owner.rect.w * 0.5f);
        _grabbed = resizable && !owner.IsDisabled() && x >= owner.rect.x + owner.rect.w - strip;
        _resized = false;
        _grabX = x;
        _grabWidth = owner.rect.w;
    }

    void UITableColumnComponent::OnDrag(UIElement& /*owner*/, float x, float /*y*/) {
        // A motion that is only down or up leaves a fill or percent column what it is
        if (!_grabbed || (!_resized && x == _grabX)) {
            return;
        }
        _resized = true;
        // By the way of the pointer, not to where the edge is now: a table scrolled to its end moves the cell as it gets narrower
        SetWidth(_grabWidth + (x - _grabX));
    }

    bool UITableColumnComponent::ClaimsDrag(const UIElement& /*owner*/, bool horizontal) const {
        return horizontal && _grabbed;
    }

    void UITableColumnComponent::OnClick(UIElement& owner) {
        if (std::exchange(_grabbed, false)) {
            return;
        }
        if (owner.IsDisabled() || sortKey.Empty() || _sortAction.Empty()) {
            return;
        }
        InputEvents::ActionEvent::Emit(_sortAction, GetSort() == UITableSort::Ascending ? _descending : sortKey);
    }

    bool UITableColumnComponent::MakesInteractive() const {
        return resizable || !sortKey.Empty();
    }

    bool UITableColumnComponent::GivesStateLook() const {
        return MakesInteractive();
    }

}  // namespace BECore
