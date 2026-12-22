#include "UISegmented.h"

#include <BECore/UI/UIChoice.h>
#include <BECore/UI/UIListItemScope.h>
#include <Generated/UISegmented.gen.hpp>

namespace BECore {

    StringView UISegmented::GetSelectedValue() const {
        return UIChoice::GetBoundValue(bind);
    }

    void UISegmented::SyncChildren() {
        const StringView chosen = GetSelectedValue();
        // Every option with the value is selected, not only the first
        UIChoice::SyncOptions(*this, [chosen](const UIElement& option) { return UIChoice::HasValue(option, chosen); }, disabled);
    }

    void UISegmented::DrawSelf(IRenderer& renderer) {
        UIElement::DrawSelf(renderer);
        SyncChildren();
    }

    void UISegmented::BindItemTokens(const UIElement& from, const UIListItemScope& scope) {
        UIElement::BindItemTokens(from, scope);
        if (const auto* part = from.Cast<UISegmented>()) {
            scope.BindName(part->bind, bind);
        }
    }

}  // namespace BECore
