#include "Clickable3DComponent.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/ActionsLibrary.h>
#include <BECore/Scene/SceneNode.h>
#include <Events/InputEvents.h>
#include <Generated/Clickable3DComponent.gen.hpp>

namespace BECore {

    void Clickable3DComponent::OnPropertyWritten(StringView field) {
        if (field.empty() || field == "actionName") {
            RegisterAction();
        }
    }

    void Clickable3DComponent::OnTargetAttached() {
        RegisterAction();
    }

    void Clickable3DComponent::RegisterAction() {
        if (!_actionName.Empty()) {
            CoreManager::GetActionsLibrary().Add(_actionName);
        }
    }

    bool Clickable3DComponent::ContainsOutputPoint(float outputX, float outputY) const {
        return !_actionName.Empty() && PointerTarget3DComponent::ContainsOutputPoint(outputX, outputY);
    }

    bool Clickable3DComponent::OnPointerPress(const PointerEvent& /*event*/) {
        const PoolString action = _actionName;  // a copy: a handler of the event may switch the scene and destroy this component
        InputEvents::ActionEvent::Emit(action, PoolString{}, GetNode().GetNodeId());
        return true;
    }

}  // namespace BECore
