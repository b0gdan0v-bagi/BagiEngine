#include "UITooltipComponent.h"

#include <BECore/UI/UIListItemScope.h>
#include <Generated/UITooltipComponent.gen.hpp>

namespace BECore {

    void UITooltipComponent::BindItemTokens(const UIComponent& from, const UIListItemScope& scope) {
        if (const auto* part = from.Cast<UITooltipComponent>()) {
            scope.BindText(part->text, text);
        }
    }

}  // namespace BECore
