#include "SceneEditCommands.h"

#include <BECore/Edit/DrawWriteLedger.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/BinaryDeserializer.h>
#include <BECore/Reflection/BinarySerializer.h>
#include <BECore/Reflection/PropertyAccess.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/UI/UICanvasComponent.h>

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

    void SceneNodePresenceCommand::Describe(EditDescription& into) const {
        into.action = _presentAfter ? EditAction::Add : EditAction::Remove;
        into.node = _node;
        into.name = _name.ToStringView();
        if (!_presentAfter) {
            _snapshot.AppendIdsBelow(into.below);
        }
    }

    void SceneComponentPresenceCommand::Describe(EditDescription& into) const {
        into.action = _presentAfter ? EditAction::Add : EditAction::Remove;
        into.node = _address.node;
        into.component = _address.type;
        into.componentPlace = _address.index;
    }

    void SceneComponentMoveCommand::Describe(EditDescription& into) const {
        into.action = EditAction::Move;
        into.node = _after.node;
        into.component = _after.type;
        into.componentPlace = _after.index;
        into.componentFrom = _before;
    }

    void SceneNodeMoveCommand::Describe(EditDescription& into) const {
        into.action = EditAction::Move;
        into.node = _node;
    }

    void CanvasListElementCommand::Describe(EditDescription& into) const {
        into.action = _presentAfter ? EditAction::Add : EditAction::Remove;
        into.node = _address.node;
        into.component = _address.type;
        into.componentPlace = _address.index;
        into.changes.push_back({"{}[{}]"_format(FormatPropertyPath(_path.segments, _path.segments.size()), _at), {}, {}});
    }

    SceneComponentPresenceCommand::SceneComponentPresenceCommand(const IComponent& component, bool presentAfter) : _address(AddressOf(component)), _presentAfter(presentAfter) {}

    bool SceneComponentPresenceCommand::Apply(Scene& scene, EditSide side, SceneEditEffect& effect) {
        if ((side == EditSide::After) == _presentAfter) {
            if (_snapshot.Restore(scene) == nullptr) {
                return false;
            }
        } else {
            IComponent* const component = FindComponentAt(scene, _address);
            if (component == nullptr) {
                return false;
            }
            // What a draw wrote is no data for an undo to bring back: its record goes with the component
            CoreManager::GetDrawWriteLedger().Release(*component);
            _snapshot = ComponentSnapshot::Of(*component);
            component->GetNode().RemoveComponent(*component);
        }
        effect = {_address.node, true};
        return true;
    }

    SceneComponentMoveCommand::SceneComponentMoveCommand(const IComponent& component, size_t before) : _after(AddressOf(component)), _before(before) {}

    bool SceneComponentMoveCommand::Apply(Scene& scene, EditSide side, SceneEditEffect& effect) {
        ComponentAddress from = _after;
        from.index = side == EditSide::Before ? _after.index : _before;
        IComponent* const component = FindComponentAt(scene, from);
        if (component == nullptr) {
            return false;
        }
        effect = {_after.node, true};
        return component->GetNode().MoveComponent(*component, side == EditSide::Before ? _before : _after.index);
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

    bool SceneNodeIdCommand::Apply(Scene& scene, EditSide side, SceneEditEffect& /*effect*/) {
        SceneNode* const node = FindNodeByRuntimeId(scene.GetRootNode(), _node);
        if (node == nullptr) {
            return false;
        }
        const PoolString id = side == EditSide::After ? _id : PoolString{};
        if (_isInstanceId) {
            node->SetInstanceId(id);
        } else {
            node->SetRefId(id);
        }
        return true;
    }

    bool IsCanvasTreeList(const PropertyPath& path) {
        const Vector<PathSegment>& segments = path.segments;
        if (segments.empty() || segments.front().kind != PathSegmentKind::Field || segments.front().text != "elements") {
            return false;
        }
        for (size_t i = 1; i < segments.size(); i += 2) {
            if (i + 1 >= segments.size() || segments[i].kind != PathSegmentKind::Index || segments[i + 1].kind != PathSegmentKind::Field) {
                return false;
            }
            // The components of an element are the end of a tree path: what is below one of them is a field of it
            if (segments[i + 1].text != "children" && !(segments[i + 1].text == "components" && i + 2 == segments.size())) {
                return false;
            }
        }
        return true;
    }

    UIElement* FindCanvasListOwner(UICanvasComponent& canvas, const PropertyPath& path) {
        return const_cast<UIElement*>(FindCanvasListOwner(eastl::as_const(canvas), path));
    }

    const UIElement* FindCanvasListOwner(const UICanvasComponent& canvas, const PropertyPath& path) {
        const Vector<IntrusivePtr<UIElement>>* list = &canvas._elements;
        UIElement* owner = nullptr;
        for (size_t i = 1; i + 1 < path.segments.size(); i += 2) {
            const uint32_t index = path.segments[i].index;
            if (index >= list->size() || !(*list)[index]) {
                return nullptr;
            }
            owner = (*list)[index].Get();
            list = &owner->children;
        }
        return owner;
    }

    void NotifyCanvasListChanged(UICanvasComponent& canvas, const PropertyPath& path) {
        if (path.segments.back().text == "components") {
            if (UIElement* const owner = FindCanvasListOwner(canvas, path)) {
                owner->ResetTheme();
            }
        }
        canvas.OnPropertyWritten("elements");
    }

    CanvasListElementCommand::CanvasListElementCommand(const IComponent& canvas, PropertyPath path, size_t at, bool presentAfter, Vector<uint8_t> saved)
        : _address(AddressOf(canvas)), _path(eastl::move(path)), _at(at), _presentAfter(presentAfter), _saved(eastl::move(saved)) {
        if (!_saved.empty()) {
            AppendSourceRefsUpFrom(canvas.GetNode(), _sources);
        }
    }

    bool CanvasListElementCommand::Apply(Scene& scene, EditSide side, SceneEditEffect& effect) {
        IComponent* const component = FindComponentAt(scene, _address);
        UICanvasComponent* const canvas = component != nullptr ? component->Cast<UICanvasComponent>() : nullptr;
        if (canvas == nullptr) {
            return false;
        }
        const String path = FormatPropertyPath(_path.segments, _path.segments.size());
        if ((side == EditSide::After) == _presentAfter) {
            BinaryDeserializer saved;
            if (!saved.LoadFromBuffer(_saved) || !RestoreListElement(TypedRef::Of(*component), path, _at, saved)) {
                return false;
            }
        } else {
            CoreManager::GetDrawWriteLedger().Release(*component);
            BinarySerializer removed;
            if (!RemoveListElement(TypedRef::Of(*component), path, _at, &removed)) {
                return false;
            }
            _saved = removed.GetData();
            _sources.clear();
            AppendSourceRefsUpFrom(component->GetNode(), _sources);
        }
        NotifyCanvasListChanged(*canvas, _path);
        effect = {_address.node, true};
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
