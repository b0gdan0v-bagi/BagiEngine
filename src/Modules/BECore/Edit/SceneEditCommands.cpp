#include "SceneEditCommands.h"

#include <BECore/Scene/IComponent.h>

namespace BECore {

    IComponent* FindComponentAt(Scene& scene, const ComponentAddress& address) {
        const SceneNode* const node = FindNodeByRuntimeId(scene.GetRootNode(), address.node);
        if (node == nullptr || address.index >= node->GetComponents().size()) {
            return nullptr;
        }
        IComponent* const component = node->GetComponents()[address.index].Get();
        return component->GetTypeMeta().typeName == address.type ? component : nullptr;
    }

    ComponentAddress AddressOf(const IComponent& component) {
        const SceneNode& node = component.GetNode();
        return {node.GetRuntimeId(), ComponentIndexOf(node, component), component.GetTypeMeta().typeName};
    }

    bool SceneNodePresenceCommand::Apply(Scene& scene, EditSide side, SceneEditEffect& effect) {
        if ((side == EditSide::After) == _presentAfter) {
            if (_snapshot.Restore(scene) == nullptr) {
                return false;
            }
            effect = {_node, true};
            return true;
        }
        SceneNode* const node = FindNodeByRuntimeId(scene.GetRootNode(), _node);
        if (node == nullptr || node->GetParent() == nullptr) {
            return false;
        }
        _snapshot = NodeSnapshot::Of(*node);
        node->GetParent()->RemoveChild(node);
        effect = {0, true};
        return true;
    }

    SceneComponentPresenceCommand::SceneComponentPresenceCommand(const IComponent& component, bool presentAfter) : _address(AddressOf(component)), _presentAfter(presentAfter) {}

    bool SceneComponentPresenceCommand::Apply(Scene& scene, EditSide side, SceneEditEffect& effect) {
        if ((side == EditSide::After) == _presentAfter) {
            if (_snapshot.Restore(scene) == nullptr) {
                return false;
            }
        } else {
            const IComponent* const component = FindComponentAt(scene, _address);
            if (component == nullptr) {
                return false;
            }
            SceneNode& node = component->GetNode();
            // A node removes by the type, the first one: with two of a type (a file may say so) the other would go
            if (node.GetComponent(_address.type).Get() != component) {
                return false;
            }
            _snapshot = ComponentSnapshot::Of(*component);
            node.RemoveComponent(PoolString::Intern(_address.type));
        }
        effect = {_address.node, true};
        return true;
    }

    bool SceneNodeMoveCommand::Apply(Scene& scene, EditSide side, SceneEditEffect& effect) {
        const NodePlace& place = side == EditSide::Before ? _before : _after;
        SceneNode* const node = FindNodeByRuntimeId(scene.GetRootNode(), _node);
        SceneNode* const parent = FindNodeByRuntimeId(scene.GetRootNode(), place.parent);
        // A null parent would mean the root to MoveNode
        if (node == nullptr || parent == nullptr || !scene.MoveNode(*node, parent, place.index)) {
            return false;
        }
        effect = {_node, true};
        return true;
    }

    bool ApplySceneEditCommand(Scene& scene, IEditCommand& command, EditSide side, SceneEditEffect& effect) {
        if (const auto* const edit = dynamic_cast<const ComponentEditCommand*>(&command)) {
            IComponent* const component = FindComponentAt(scene, edit->GetAddress());
            if (component == nullptr) {
                return false;
            }
            effect.node = edit->GetAddress().node;
            return edit->Apply(*component, side);
        }
        // A scene history holds commands of these two kinds only
        return static_cast<SceneEditCommand&>(command).Apply(scene, side, effect);
    }

}  // namespace BECore
