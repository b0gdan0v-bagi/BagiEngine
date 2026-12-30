#include "ClickableComponent.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/ActionsLibrary.h>
#include <BECore/Scene/SceneNode.h>
#include <Events/InputEvents.h>
#include <Generated/ClickableComponent.gen.hpp>

namespace BECore {

    void ClickableComponent::OnPropertyWritten(StringView field) {
        if (field.empty() || field == "actionName") {
            RegisterAction();
        }
    }

    void ClickableComponent::OnTargetAttached() {
        RegisterAction();
    }

    void ClickableComponent::RegisterAction() {
        if (!_actionName.Empty()) {
            CoreManager::GetActionsLibrary().Add(_actionName);
        }
    }

    bool ClickableComponent::ContainsScenePoint(float sceneX, float sceneY) const {
        if (_actionName.Empty() && !_blocksInput) {
            return false;
        }
        if (_shape == ClickableShape::Ellipse) {
            return ShapeContains(PointerShape{PointerShapeKind::Ellipse}, sceneX, sceneY);
        }
        return PointerTargetComponent::ContainsScenePoint(sceneX, sceneY);
    }

    bool ClickableComponent::OnPointerPress(const PointerEvent& /*event*/) {
        const PoolString action = _actionName;  // a copy: a handler of the event may switch the scene and destroy this component
        if (!action.Empty()) {
            InputEvents::ActionEvent::Emit(action, PoolString{}, GetNode().GetNodeId());
        }
        return true;
    }

}  // namespace BECore
