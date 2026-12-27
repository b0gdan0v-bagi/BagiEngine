#include "ColliderEditSession.h"

#include <BECore/Edit/PlayEvents.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNode.h>
#include <Events/SceneEvents.h>
#include <Physics/Components/ColliderComponent.h>
#include <Widgets/SceneEditor/HierarchyModel.h>
#include <Widgets/Viewport/ViewportDragScene.h>

namespace BECore {

    namespace {

        Scene* FindActiveScene() {
            SceneManager* const sceneManager = CoreManager::FindSceneManager();
            return sceneManager != nullptr ? sceneManager->GetActiveScene() : nullptr;
        }

    }  // namespace

    ColliderEditSession::ColliderEditSession() {
        Subscribe<SceneEvents::SceneStructureEditedEvent, &ColliderEditSession::OnSceneStructureEdited>(this);
        Subscribe<SceneEvents::SceneNodeRemovingEvent, &ColliderEditSession::OnSceneNodeRemoving>(this);
        Subscribe<ScenesWillRestoreEvent, &ColliderEditSession::OnScenesWillRestore>(this);
    }

    // The collider is held by a pointer whose class is complete here
    ColliderEditSession::~ColliderEditSession() = default;

    const ColliderComponent* ColliderEditSession::GetCollider() const {
        return _collider.Get();
    }

    bool ColliderEditSession::Begin(Scene& scene, ColliderComponent& collider, ColliderHandleId handle, Vec2 point, float snapStep) {
        if (IsActive()) {
            return false;
        }
        const Optional<ColliderDimensions> stored = ReadColliderDimensions(collider);
        const Optional<ColliderOutline> outline = OutlineCollider(collider);
        if (!stored || !outline) {
            return false;
        }
        const auto grabbed = eastl::find_if(outline->handles.begin(), outline->handles.end(), [handle](const ColliderHandle& candidate) { return candidate.id == handle; });
        if (grabbed == outline->handles.end()) {
            return false;
        }
        _scene = &scene;
        _node = &collider.GetNode();
        _collider = IntrusivePtr<ColliderComponent>(&collider);
        _handle = handle;
        _before = *stored;
        _after = *stored;
        _press = point;
        _grip = grabbed->position - point;
        _snapStep = snapStep;
        Emit(ColliderEditPhase::Begin, true);
        return true;
    }

    bool ColliderEditSession::CanContinue(Scene* activeScene) const {
        if (!IsActive() || activeScene == nullptr || activeScene != _scene || !HierarchyModel::FindNode(activeScene->GetRootNode(), _node)) {
            return false;
        }
        const auto& components = _node->GetComponents();
        return eastl::any_of(components.begin(), components.end(), [this](const auto& component) { return component.Get() == _collider.Get(); });
    }

    void ColliderEditSession::Update(Scene& scene, Vec2 point, bool keepAspect) {
        if (!CanContinue(&scene)) {
            return;
        }
        // A press that has not moved is no edit: a size that fits the box of the node stays so
        const Optional<ColliderDimensions> dragged =
            point == _press ? Optional<ColliderDimensions>(_before) : DragColliderHandle(*_collider, _before, _handle, point + _grip, {.snapStep = _snapStep, .keepAspect = keepAspect});
        if (!dragged || *dragged == _after) {
            return;
        }
        _after = *dragged;
        WriteColliderDimensions(*_collider, _after);
        Emit(ColliderEditPhase::Change, true);
    }

    void ColliderEditSession::Finish(Scene& scene) {
        if (!IsActive()) {
            return;
        }
        if (_after == _before || !CanContinue(&scene)) {
            Abort(&scene);
            return;
        }
        Emit(ColliderEditPhase::Commit, true);
        End();
    }

    void ColliderEditSession::Abort(Scene* activeScene) {
        if (!IsActive()) {
            return;
        }
        // A switch of the active scene ends the drag, and the scene left still gets its sizes back
        const bool found = CanContinue(FindDragScene(activeScene, _scene));
        if (found) {
            WriteColliderDimensions(*_collider, _before);
        }
        Emit(ColliderEditPhase::Cancel, found);
        End();
    }

    void ColliderEditSession::Emit(ColliderEditPhase phase, bool found) {
        ColliderEditEvent::Emit(phase, _scene, found ? _node : nullptr, found ? _collider.Get() : nullptr, _before, _after);
    }

    void ColliderEditSession::OnSceneStructureEdited(const SceneEvents::SceneStructureEditedEvent& /*event*/) {
        // Asked now: by the next frame a new node may have the address of one the drag lost
        if (Scene* const active = FindActiveScene(); IsActive() && !CanContinue(active)) {
            Abort(active);
        }
    }

    void ColliderEditSession::OnSceneNodeRemoving(const SceneEvents::SceneNodeRemovingEvent& event) {
        if (IsActive() && event.scene == _scene && HierarchyModel::ContainsNode(*event.node, _node)) {
            Abort(FindActiveScene());
        }
    }

    void ColliderEditSession::OnScenesWillRestore() {
        Abort(FindActiveScene());
    }

    void ColliderEditSession::End() {
        _collider.Reset();
        _node = nullptr;
        _scene = nullptr;
    }

}  // namespace BECore
