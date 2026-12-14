#include "UISegmented.h"

#include <BECore/UI/UIChoice.h>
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

}  // namespace BECore
