#include "SceneNode.h"

#include <BECore/Reflection/ClassMeta.h>
#include <BECore/Scene/Components/RectComponent.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/Scene.h>
#include <Generated/SceneNode.gen.hpp>

namespace BECore {

    namespace {

        /// The place of @p child, or the end. Searched from the tail: removing the last child, the common case, finds it at once
        SceneNode::ChildList::iterator FindChildPlace(SceneNode::ChildList& children, const SceneNode& child) {
            const auto at = eastl::find_if(children.rbegin(), children.rend(), [&child](const IntrusivePtr<SceneNode>& node) { return node.Get() == &child; });
            return at == children.rend() ? children.end() : children.begin() + (children.rend() - at - 1);
        }

    }  // namespace

    uint64_t SceneNode::NextRuntimeId() {
        static std::atomic<uint64_t> lastId{0};
        return lastId.fetch_add(1, std::memory_order_relaxed) + 1;
    }

    void SceneNode::MarkChildrenChanged() {
        static std::atomic<uint64_t> lastRevision{0};
        _childrenRevision = lastRevision.fetch_add(1, std::memory_order_relaxed) + 1;
    }

    SceneNode* FindNodeByRuntimeId(SceneNode& root, uint64_t id) {
        if (root.GetRuntimeId() == id) {
            return &root;
        }
        for (const auto& child : root.GetChildren()) {
            if (SceneNode* found = FindNodeByRuntimeId(*child, id)) {
                return found;
            }
        }
        return nullptr;
    }

    void CollectRuntimeIds(const SceneNode& root, Vector<uint64_t>& out) {
        out.push_back(root.GetRuntimeId());
        for (const auto& child : root.GetChildren()) {
            CollectRuntimeIds(*child, out);
        }
    }

    size_t CountSubtreeNodes(const SceneNode& root) {
        size_t count = 1;
        for (const auto& child : root.GetChildren()) {
            count += CountSubtreeNodes(*child);
        }
        return count;
    }

    SceneNode::~SceneNode() {
        // Only a node with a scene has a cached place, and then _transform is current
        if (_scene != nullptr && _transform != nullptr) {
            _transform->InvalidateWorld();
        }
        for (const auto& component : _components) {
            Detach(*component);
        }
        for (const auto& child : _children) {
            if (child->_parent == this) {
                child->_parent = nullptr;
                // Left on its own by a node that was taken out of the scene, it is as much out of it
                child->_takenOut = child->_scene != nullptr;
                child->InvalidateWorlds();
            }
        }
    }

    SceneNode* SceneNode::GetParent() const {
        return _parent;
    }

    Scene* SceneNode::TryGetScene() const {
        return IsTakenOut() ? nullptr : _scene;
    }

    Scene* SceneNode::IndexingScene() const {
        if (_scene != nullptr) {
            return _scene;
        }
        return _parent != nullptr && !IsTakenOut() ? _parent->IndexingScene() : nullptr;
    }

    bool SceneNode::IsPendingRemoval() const {
        for (const SceneNode* node = this; node != nullptr; node = node->_parent) {
            if (node->_pendingRemoval) {
                return true;
            }
        }
        return false;
    }

    bool SceneNode::IsDescendantOf(const SceneNode& ancestor) const {
        for (const SceneNode* node = _parent; node != nullptr; node = node->_parent) {
            if (node == &ancestor) {
                return true;
            }
        }
        return false;
    }

    size_t SceneNode::GetDepth() const {
        size_t depth = 0;
        for (const SceneNode* node = _parent; node != nullptr; node = node->_parent) {
            ++depth;
        }
        return depth;
    }

    const SceneNode::ChildList& SceneNode::GetChildren() const {
        return _children;
    }

    IntrusivePtr<SceneNode> SceneNode::AddChild(PoolString name) {
        ASSERT(_scene != nullptr);
        auto child = _scene->CreateNode(name, this);
        return child;
    }

    void SceneNode::RemoveChild(SceneNode* child) {
        if (!child) {
            return;
        }

        auto it = FindChildPlace(_children, *child);
        if (it == _children.end()) {
            return;
        }
        // While the subtree still stands where it was; one that was out of the live tree already has been told
        Scene* const telling = (*it)->TryGetScene();
        // A hook may take out this node or the child: both stay until the call ends
        const IntrusivePtr<SceneNode> self(telling != nullptr ? this : nullptr);
        const IntrusivePtr<SceneNode> leaving = *it;
        if (telling != nullptr) {
            telling->BeginSubtreeRemoval({});
            leaving->NotifyDetachedSubtree();
            telling->EndSubtreeRemoval({});
            // Looked up again: a hook may have changed the list, or taken the child out itself
            it = FindChildPlace(_children, *leaving);
            if (it == _children.end()) {
                return;
            }
        }
        // The draw list must not outlive the removed subtree, and its components leave the update lists
        if (Scene* const scene = IndexingScene()) {
            scene->NodeRemoved(*leaving, {});
        }
        leaving->_parent = nullptr;
        leaving->_takenOut = leaving->_scene != nullptr;
        leaving->InvalidateWorlds();
        _children.erase(it);
        MarkChildrenChanged();
    }

    void SceneNode::LinkParents() {
        if (_scene != nullptr) {
            return;
        }
        for (auto& child : _children) {
            child->_parent = this;
            child->LinkParents();
        }
    }

    void SceneNode::RestoreRuntimeId(uint64_t id, PassKey<NodeSnapshot>) {
        ASSERT(_scene == nullptr);
        _runtimeId = id;
    }

    void SceneNode::AddComponent(IntrusivePtr<IComponent> component) {
        if (!component) {
            return;
        }

        if (!component->AllowsSeveral()) {
            RemoveComponent(PoolString::Intern(component->GetTypeMeta().typeName));
        }

        component->_node = this;
        _components.push_back(component);
        RefreshGeometry();
        InvalidateWorldsFor(*component);
        if (_scene) {
            _scene->ComponentsChanged(*component, {});
        }
        component->Initialize();
        NotifyAttached(*component);
        if (component->AllowsSeveral()) {
            OrderUpdaters();
        }
    }

    bool SceneNode::InsertComponent(IntrusivePtr<IComponent> component, size_t index) {
        if (!component || component->_node != nullptr || (!component->AllowsSeveral() && GetComponent(component->GetTypeMeta().typeName))) {
            return false;
        }
        IComponent& inserted = *component;
        inserted._node = this;
        const size_t place = eastl::min(index, _components.size());
        _components.insert(_components.begin() + static_cast<ptrdiff_t>(place), eastl::move(component));
        RefreshGeometry();
        InvalidateWorldsFor(inserted);
        if (_scene) {
            _scene->ComponentsChanged(inserted, {});
        }
        NotifyAttached(inserted);
        if (inserted.AllowsSeveral()) {
            OrderUpdaters();
        }
        return true;
    }

    bool SceneNode::AppendLoadedComponent(IntrusivePtr<IComponent> component) {
        if (_scene != nullptr || _parent != nullptr || !component || component->_node != nullptr || (!component->AllowsSeveral() && GetComponent(component->GetTypeMeta().typeName))) {
            return false;
        }
        _components.push_back(eastl::move(component));
        return true;
    }

    SceneNode::ChildList SceneNode::TakeLoadedChildren() {
        if (_scene != nullptr) {
            return {};
        }
        ChildList taken = eastl::move(_children);
        _children.clear();
        MarkChildrenChanged();
        for (const auto& child : taken) {
            child->_parent = nullptr;
        }
        return taken;
    }

    void SceneNode::RemoveComponent(PoolString typeName) {
        if (IComponent* const found = SearchComponent(typeName.ToStringView())) {
            RemoveComponent(*found);
        }
    }

    void SceneNode::RemoveComponent(IComponent& component) {
        if (FindPlace(component) == _components.end()) {
            return;
        }
        const bool live = TryGetScene() != nullptr;
        // A hook may take out this node
        const IntrusivePtr<SceneNode> self(live ? this : nullptr);
        // The component may die with the list's reference, and its destructor must find the node as it is after the removal
        const IntrusivePtr<IComponent> removed(&component);
        // First, while the node and the update lists are as they were
        if (live) {
            NotifyDetached(*removed);
        }
        // Looked up after the hook, which may have changed the list, or taken the component out itself
        const auto it = FindPlace(*removed);
        if (it == _components.end()) {
            return;
        }
        if (_scene) {
            _scene->RemoveUpdaters(*removed, {});
        }
        // While the transform still knows the node: those below lose it as their parent
        if (removed.Get() == _transform) {
            _transform->InvalidateWorld();
        }
        const bool wasRect = removed.Get() == _rect;
        Detach(*removed);
        _components.erase(it);
        RefreshGeometry();
        if (wasRect && _transform != nullptr) {
            _transform->InvalidateWorld();
        }
        if (_scene) {
            _scene->ComponentsChanged(*removed, {});
        }
    }

    bool SceneNode::MoveComponent(IComponent& component, size_t index) {
        const auto it = FindPlace(component);
        if (it == _components.end()) {
            return false;
        }
        const size_t place = eastl::min(index, _components.size() - 1);
        if (place == static_cast<size_t>(it - _components.begin())) {
            return true;  // ordering the updates anew would move the node's ahead of the others
        }
        const IntrusivePtr<IComponent> moved = *it;
        _components.erase(it);
        _components.insert(_components.begin() + static_cast<ptrdiff_t>(place), moved);
        RefreshGeometry();
        if (_scene) {
            _scene->ComponentsChanged(*moved, {});
        }
        if (moved->AllowsSeveral()) {
            OrderUpdaters();
        }
        return true;
    }

    SceneNode::ComponentList::iterator SceneNode::FindPlace(const IComponent& component) {
        return eastl::find_if(_components.begin(), _components.end(), [&component](const IntrusivePtr<IComponent>& held) { return held.Get() == &component; });
    }

    void SceneNode::OrderUpdaters() {
        const auto allowsSeveral = [](const IntrusivePtr<IComponent>& component) { return component->AllowsSeveral(); };
        // One alone has no order to keep
        if (_scene == nullptr || eastl::count_if(_components.begin(), _components.end(), allowsSeveral) < 2) {
            return;
        }
        // A run calls the last registered first, so the first of the node goes to the end last
        for (auto it = _components.rbegin(); it != _components.rend(); ++it) {
            if (allowsSeveral(*it)) {
                _scene->MoveUpdatersToEnd(**it, {});
            }
        }
    }

    IComponent* SceneNode::SearchComponent(StringView typeName) const {
        auto it = eastl::find_if(_components.begin(), _components.end(), [&typeName](const IntrusivePtr<IComponent>& comp) { return comp->GetTypeMeta().typeName == typeName; });
        return it != _components.end() ? it->Get() : nullptr;
    }

    IntrusivePtr<IComponent> SceneNode::GetComponent(StringView typeName) const {
        return IntrusivePtr<IComponent>(SearchComponent(typeName));
    }

    TransformComponent* SceneNode::FindTransform() const {
        if (_scene == nullptr) {
            return SearchComponent<TransformComponent>();
        }
        ASSERT(_transform == SearchComponent<TransformComponent>(), "The components of a node in a scene were written past the node");
        return _transform;
    }

    RectComponent* SceneNode::FindRect() const {
        if (_scene == nullptr) {
            return SearchComponent<RectComponent>();
        }
        ASSERT(_rect == SearchComponent<RectComponent>(), "The components of a node in a scene were written past the node");
        return _rect;
    }

    void SceneNode::RefreshGeometry() {
        _transform = SearchComponent<TransformComponent>();
        _rect = SearchComponent<RectComponent>();
    }

    void SceneNode::LinkSubtree() {
        // A load wrote the list directly, and the first OnAttached() may ask for a sibling listed after its component
        RefreshGeometry();
        if (_transform != nullptr) {
            _transform->_node = this;
        }
        if (_rect != nullptr) {
            _rect->_node = this;
        }
        for (auto& child : _children) {
            child->_parent = this;
            child->LinkSubtree();
        }
    }

    void SceneNode::AttachSubtree(Scene* scene, SceneNode* parent) {
        _scene = scene;
        _parent = parent;

        for (auto& comp : _components) {
            comp->_node = this;
            NotifyAttached(*comp);
        }
        OrderUpdaters();

        // Components add, insert and remove children here and further down. Whoever adds one wires it, so those without a scene are the ones still
        // waiting. When the child just attached has left its place, an earlier one is gone and a waiting one may have moved below the index
        for (size_t i = 0; i < _children.size();) {
            const IntrusivePtr<SceneNode> child = _children[i];  // it may be removed while it attaches
            if (child->_scene != nullptr) {
                ++i;
                continue;
            }
            child->AttachSubtree(scene, this);
            i = i < _children.size() && _children[i].Get() == child.Get() ? i + 1 : 0;
        }
    }

    bool SceneNode::IsTakenOut() const {
        for (const SceneNode* node = this; node != nullptr; node = node->_parent) {
            if (node->_takenOut) {
                return true;
            }
        }
        return false;
    }

    void SceneNode::InvalidateWorlds() {
        if (TransformComponent* const transform = FindTransform()) {
            transform->InvalidateWorld();
        } else {
            InvalidateWorldsBelow();
        }
    }

    void SceneNode::InvalidateWorldsBelow() {
        for (const auto& child : _children) {
            child->InvalidateWorlds();
        }
    }

    void SceneNode::InvalidateWorldsFor(const IComponent& component) {
        if (&component == _transform) {
            // Past the early exit of a stale transform: a new one is stale, and those below may be clean under the former parent
            _transform->InvalidateWorld();
            InvalidateWorldsBelow();
        } else if (&component == _rect && _transform != nullptr) {
            _transform->InvalidateWorld();
        }
    }

    void SceneNode::NotifyAttached(IComponent& component) {
        component._toldDetached = false;
        component.OnAttached();
    }

    void SceneNode::NotifyDetached(IComponent& component) const {
        if (component._node == this && !component._toldDetached) {
            // Set first: the hook may remove its own component or node, which asks again
            component._toldDetached = true;
            component.OnDetached();
        }
    }

    void SceneNode::NotifyDetachedSubtree() {
        // A hook may add and remove here and further down, so the walks go by index and hold what they tell. When that one has left its place,
        // the walk starts over: nobody is told twice
        for (size_t i = 0; i < _components.size();) {
            const IntrusivePtr<IComponent> component = _components[i];
            NotifyDetached(*component);
            i = i < _components.size() && _components[i] == component ? i + 1 : 0;
        }
        for (size_t i = 0; i < _children.size();) {
            const IntrusivePtr<SceneNode> child = _children[i];
            child->NotifyDetachedSubtree();
            i = i < _children.size() && _children[i] == child ? i + 1 : 0;
        }
    }

    void SceneNode::Detach(IComponent& component) const {
        if (component._node == this) {
            component._node = nullptr;
        }
    }

    PoolString SceneNode::GetName() const {
        return _name;
    }

    void SceneNode::SetName(PoolString name) {
        _name = name;
        if (_parent != nullptr) {
            _parent->MarkChildrenChanged();
        }
    }

    int32_t SceneNode::GetLayer() const {
        return _layer;
    }

    void SceneNode::SetLayer(int32_t layer) {
        if (_scene && layer != _layer) {
            _scene->NodeOrderChanged({});
        }
        _layer = layer;
    }

    int32_t SceneNode::GetDrawKey() const {
        return _drawKey;
    }

    void SceneNode::SetDrawKey(int32_t key) {
        if (_scene && key != _drawKey) {
            _scene->NodeOrderChanged({});
        }
        _drawKey = key;
    }

    bool SceneNode::IsVisible() const {
        return _visible;
    }

    void SceneNode::SetVisible(bool visible) {
        if (_scene && visible != _visible) {
            _scene->NodeVisibilityChanged({});
        }
        _visible = visible;
    }

    bool SceneNode::IsDrawn() const {
        return _visible && !_withheld;
    }

    void SceneNode::SetWithheld(bool withheld, PassKey<WorldStreamingComponent>) {
        // Not _scene: a piece that somebody else took out may name a scene that is gone
        if (Scene* const scene = TryGetScene(); scene != nullptr && withheld != _withheld) {
            scene->NodeVisibilityChanged({});
        }
        _withheld = withheld;
    }

    bool SceneNode::IsVisibleInTree() const {
        for (const SceneNode* node = this; node != nullptr; node = node->_parent) {
            if (!node->IsDrawn()) {
                return false;
            }
        }
        return true;
    }

    bool SceneNode::IsDrawGroup() const {
        return eastl::any_of(_components.begin(), _components.end(), [](const IntrusivePtr<IComponent>& component) { return component->IsDrawGroup(); });
    }

    PoolString SceneNode::GetSourceRef() const {
        return _sourceRef;
    }

    void SceneNode::SetSourceRef(PoolString sourceRef) {
        // It moves the ids below to another scope
        if (Scene* const scene = IndexingScene(); scene != nullptr && sourceRef != _sourceRef) {
            scene->NodeIdsChanged({});
        }
        _sourceRef = sourceRef;
    }

    void SceneNode::SetRefId(PoolString id) {
        if (Scene* const scene = IndexingScene(); scene != nullptr && id != _refId) {
            scene->NodeIdsChanged({});
        }
        _refId = id;
    }

    void SceneNode::SetInstanceId(PoolString id) {
        if (Scene* const scene = IndexingScene(); scene != nullptr && id != _instanceId) {
            scene->NodeIdsChanged({});
        }
        _instanceId = id;
    }

    EditorFlags SceneNode::GetEditorFlags() const {
        return _editorFlags;
    }

    void SceneNode::SetEditorFlags(EditorFlags flags) {
        if (_scene && flags != _editorFlags) {
            _scene->NodeVisibilityChanged({});
        }
        _editorFlags = flags;
    }

    bool SceneNode::HasEditorFlag(EditorFlags flag) const {
        return (_editorFlags & flag) != EditorFlags::None;
    }

    bool SceneNode::IsGenerated() const {
        return _generated;
    }

    void SceneNode::SetGenerated(bool generated) {
        _generated = generated;
    }

    bool SceneNode::IsGeneratedInTree() const {
        for (const SceneNode* node = this; node->GetParent() != nullptr; node = node->GetParent()) {
            if (node->IsGenerated()) {
                return true;
            }
        }
        return false;
    }

    bool SceneNode::IsSpawned() const {
        return _spawned;
    }

    void SceneNode::SetSpawned(bool spawned) {
        _spawned = spawned;
    }

    const SceneNode::ComponentList& SceneNode::GetComponents() const {
        return _components;
    }

}  // namespace BECore
