#pragma once

#include <BECore/Edit/PlayEvents.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Math/Vec2.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
#include <Events/SceneEvents.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/SceneEditor/HierarchyModel.h>
#include <Widgets/Viewport/ViewportDragScene.h>

namespace BECore {

    /**
     * @brief One drag of a handle that edits a value of a component: the life of the drag and its events. No ImGui.
     *
     * The contract of GizmoEditSession: every update counts from the value at the press, Finish() tells a @c Commit only when the stored value moved and a @c Cancel otherwise,
     * and Abort() gives the stored value back. Nothing is written before the node and its component are found in the tree of the scene of the drag, and the drag ends at once when a
     * client's structural edit takes either away or the scenes are restored. A removal of the node or the component through the edit history ends
     * it ahead of what the removal keeps for the undo, and a Play ahead of what it captures for its Stop.
     *
     * `TSession` derives from it, grabs the handle and calls Start(), and computes the value and calls Apply(). It makes this class a friend and has
     * `void Write(const TValue&)` into `_component` and `void EmitEdit(TPhase, const Scene*, SceneNode*, TComponent*, const TValue& before, const TValue& after)`.
     * Its destructor is made where `TComponent` is complete.
     */
    template <typename TSession, typename TComponent, typename TValue, typename TPhase>
    class ComponentDragSession : public SubscriptionHolder {
    public:
        /// True while the drag can go on in @p activeScene: it is the scene of the drag, and the node is in its tree and holds the component
        [[nodiscard]] bool CanContinue(Scene* activeScene) const {
            if (!IsActive() || activeScene == nullptr || activeScene != _scene || !HierarchyModel::FindNode(activeScene->GetRootNode(), _node)) {
                return false;
            }
            const auto& components = _node->GetComponents();
            return eastl::any_of(components.begin(), components.end(), [this](const auto& component) { return component.Get() == _component.Get(); });
        }

        /// The release
        void Finish(Scene& scene) {
            if (!IsActive()) {
                return;
            }
            if (_after == _before || !CanContinue(&scene)) {
                Abort(&scene);
                return;
            }
            Emit(TPhase::Commit, true);
            End();
        }

        /// Gives back the value of the press, when the component is still in the scene of the drag (FindDragScene(): also after a switch of the active scene), and tells
        /// @c Cancel. Nothing for no drag
        void Abort(Scene* activeScene) {
            if (!IsActive()) {
                return;
            }
            // A switch of the active scene ends the drag, and the scene left still gets its value back
            const bool found = CanContinue(FindDragScene(activeScene, _scene));
            if (found) {
                Session().Write(_before);
            }
            Emit(TPhase::Cancel, found);
            End();
        }

        [[nodiscard]] bool IsActive() const {
            return _component != nullptr;
        }

    protected:
        ComponentDragSession() {
            Subscribe<SceneEvents::SceneStructureEditedEvent, &ComponentDragSession::OnSceneStructureEdited>(this);
            Subscribe<SceneEvents::SceneNodeRemovingEvent, &ComponentDragSession::OnSceneNodeRemoving>(this);
            Subscribe<SceneEvents::SceneComponentRemovingEvent, &ComponentDragSession::OnSceneComponentRemoving>(this);
            Subscribe<ScenesWillRestoreEvent, &ComponentDragSession::OnScenesWillRestore>(this);
            Subscribe<ScenesWillCaptureEvent, &ComponentDragSession::OnScenesWillCapture>(this);
        }

        ~ComponentDragSession() override = default;

        /// Takes the drag of @p component, pressed at @p point with the handle at @p handle (scene units), and tells @c Begin
        void Start(Scene& scene, TComponent& component, const TValue& value, Vec2 point, Vec2 handle) {
            _scene = &scene;
            _node = &component.GetNode();
            _component = IntrusivePtr<TComponent>(&component);
            _before = value;
            _after = value;
            _press = point;
            _grip = handle - point;
            Emit(TPhase::Begin, true);
        }

        /// Writes @p value and tells @c Change when there is one and it differs from the last
        void Apply(const Optional<TValue>& value) {
            if (!value || *value == _after) {
                return;
            }
            _after = *value;
            Session().Write(_after);
            Emit(TPhase::Change, true);
        }

        // Held, so that no new component takes its address while the drag looks for it
        IntrusivePtr<TComponent> _component;
        TValue _before{};
        Vec2 _press;
        Vec2 _grip;  // from the pointer to the handle

    private:
        TSession& Session() {
            return static_cast<TSession&>(*this);
        }

        void Emit(TPhase phase, bool found) {
            Session().EmitEdit(phase, _scene, found ? _node : nullptr, found ? _component.Get() : nullptr, _before, _after);
        }

        void OnSceneStructureEdited(const SceneEvents::SceneStructureEditedEvent& /*event*/) {
            // Asked now: by the next frame a new node may have the address of one the drag lost
            if (Scene* const active = CoreManager::FindActiveScene(); IsActive() && !CanContinue(active)) {
                Abort(active);
            }
        }

        void OnSceneNodeRemoving(const SceneEvents::SceneNodeRemovingEvent& event) {
            if (IsActive() && event.scene == _scene && HierarchyModel::ContainsNode(*event.node, _node)) {
                Abort(CoreManager::FindActiveScene());
            }
        }

        void OnSceneComponentRemoving(const SceneEvents::SceneComponentRemovingEvent& event) {
            if (IsActive() && event.component == static_cast<const IComponent*>(_component.Get())) {
                Abort(CoreManager::FindActiveScene());
            }
        }

        void OnScenesWillRestore() {
            Abort(CoreManager::FindActiveScene());
        }

        void OnScenesWillCapture() {
            Abort(CoreManager::FindActiveScene());
        }

        void End() {
            _component.Reset();
            _node = nullptr;
            _scene = nullptr;
        }

        const Scene* _scene = nullptr;  // compared with the active scene, never dereferenced
        SceneNode* _node = nullptr;     // dereferenced only once found in the tree
        TValue _after{};
    };

}  // namespace BECore
