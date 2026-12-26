#include "UIInputClicker.h"

#include <BECore/UI/UIElement.h>
#include <BECore/UI/UIListItemScope.h>
#include <Events/InputEvents.h>
#include <Generated/UIInputClicker.gen.hpp>

namespace BECore {

    void UIInputClicker::OnClick(UIElement& owner) {
        if (owner.IsDisabled() || action.Empty()) {
            return;
        }
        InputEvents::ActionEvent::Emit(action, value, owner.canvasNode);
    }

    bool UIInputClicker::MakesInteractive() const {
        return true;
    }

    bool UIInputClicker::GivesStateLook() const {
        return stateLook;
    }

    void UIInputClicker::BindItemTokens(const UIComponent& from, const UIListItemScope& scope) {
        if (const auto* part = from.Cast<UIInputClicker>()) {
            scope.BindIndex(part->action, action);
            scope.BindIndex(part->value, value);
        }
    }

}  // namespace BECore
