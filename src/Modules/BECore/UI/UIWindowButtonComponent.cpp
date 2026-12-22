#include "UIWindowButtonComponent.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/UI/UIElement.h>
#include <BECore/UI/UIWindows.h>
#include <Generated/UIWindowButtonComponent.gen.hpp>

namespace BECore {

    void UIWindowButtonComponent::OnClick(UIElement& owner) {
        if (owner.IsDisabled()) {
            return;
        }
        // Copies: a handler of the close may switch the scene and destroy this component
        const PoolString closed = close;
        const PoolString opened = open;
        UIWindows& windows = CoreManager::GetUIWindows();
        if (!closed.Empty()) {
            windows.Close(closed);
        }
        if (!opened.Empty()) {
            windows.Open(opened);
        }
    }

    bool UIWindowButtonComponent::MakesInteractive() const {
        return true;
    }

}  // namespace BECore
