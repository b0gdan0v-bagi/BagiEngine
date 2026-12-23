#include "UITableColumnComponent.h"

#include <BECore/UI/UIChoice.h>
#include <BECore/UI/UIDropdown.h>
#include <BECore/UI/UIElement.h>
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

    void UITableColumnComponent::OnClick(UIElement& owner) {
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
