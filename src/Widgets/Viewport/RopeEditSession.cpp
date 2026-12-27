#include "RopeEditSession.h"

#include <BECore/Edit/PlayEvents.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNode.h>
#include <Events/SceneEvents.h>
#include <Physics/Components/RopeComponent.h>
#include <Widgets/SceneEditor/HierarchyModel.h>
#include <Widgets/Viewport/ViewportDragScene.h>

namespace BECore {

    namespace {

        Scene* FindActiveScene() {
            SceneManager* const sceneManager = CoreManager::FindSceneManager();
            return sceneManager != nullptr ? sceneManager->GetActiveScene() : nullptr;
        }

    }  // namespace

    RopeEditSession::RopeEditSession() {
        Subscribe<SceneEvents::SceneStructureEditedEvent, &RopeEditSession::OnSceneStructureEdited>(this);
        Subscribe<SceneEvents::SceneNodeRemovingEvent, &RopeEditSession::OnSceneNodeRemoving>(this);
        Subscribe<ScenesWillRestoreEvent, &RopeEditSession::OnScenesWillRestore>(this);
    }

    // The rope is held by a pointer whose class is complete here
    RopeEditSession::~RopeEditSession() = default;

    const RopeComponent* RopeEditSession::GetRope() const {
        return _rope.Get();
    }

    bool RopeEditSession::Begin(Scene& scene, RopeComponent& rope, RopeEnd end, Vec2 point) {
        if (IsActive()) {
            return false;
        }
        const auto handles = FindRopeHandles(rope, _pathBuffer);
        const auto grabbed = eastl::find_if(handles.begin(), handles.end(), [end](const RopeHandle& handle) { return handle.end == end; });
        if (grabbed == handles.end()) {
            return false;
        }
        _scene = &scene;
        _node = &rope.GetNode();
        _rope = IntrusivePtr<RopeComponent>(&rope);
        _end = end;
        _before = (end == RopeEnd::Start ? rope.GetStart() : rope.GetEnd()).offset;
        _after = _before;
        _press = point;
        _grip = grabbed->position - point;
        Emit(RopeEditPhase::Begin, true);
        return true;
    }

    bool RopeEditSession::CanContinue(Scene* activeScene) const {
        if (!IsActive() || activeScene == nullptr || activeScene != _scene || !HierarchyModel::FindNode(activeScene->GetRootNode(), _node)) {
            return false;
        }
        const auto& components = _node->GetComponents();
        return eastl::any_of(components.begin(), components.end(), [this](const auto& component) { return component.Get() == _rope.Get(); });
    }

    void RopeEditSession::Update(Scene& scene, Vec2 point) {
        if (!CanContinue(&scene)) {
            return;
        }
        // A press that has not moved is no edit: the offset keeps its bits
        const Optional<Vec3> dragged = point == _press ? Optional<Vec3>(_before) : DragRopeHandle(*_rope, _end, _before, point + _grip, _pathBuffer);
        if (!dragged || *dragged == _after) {
            return;
        }
        _after = *dragged;
        Write(_after);
        Emit(RopeEditPhase::Change, true);
    }

    void RopeEditSession::Finish(Scene& scene) {
        if (!IsActive()) {
            return;
        }
        if (_after == _before || !CanContinue(&scene)) {
            Abort(&scene);
            return;
        }
        Emit(RopeEditPhase::Commit, true);
        End();
    }

    void RopeEditSession::Abort(Scene* activeScene) {
        if (!IsActive()) {
            return;
        }
        // A switch of the active scene ends the drag, and the scene left still gets its offset back
        const bool found = CanContinue(FindDragScene(activeScene, _scene));
        if (found) {
            Write(_before);
        }
        Emit(RopeEditPhase::Cancel, found);
        End();
    }

    void RopeEditSession::Write(const Vec3& offset) {
        RopePin pin = _end == RopeEnd::Start ? _rope->GetStart() : _rope->GetEnd();
        pin.offset = offset;
        if (_end == RopeEnd::Start) {
            _rope->SetStart(pin);
        } else {
            _rope->SetEnd(pin);
        }
    }

    void RopeEditSession::Emit(RopeEditPhase phase, bool found) {
        RopeEditEvent::Emit(phase, _scene, found ? _node : nullptr, found ? _rope.Get() : nullptr, _end, _before, _after);
    }

    void RopeEditSession::OnSceneStructureEdited(const SceneEvents::SceneStructureEditedEvent& /*event*/) {
        // Asked now: by the next frame a new node may have the address of one the drag lost
        if (Scene* const active = FindActiveScene(); IsActive() && !CanContinue(active)) {
            Abort(active);
        }
    }

    void RopeEditSession::OnSceneNodeRemoving(const SceneEvents::SceneNodeRemovingEvent& event) {
        if (IsActive() && event.scene == _scene && HierarchyModel::ContainsNode(*event.node, _node)) {
            Abort(FindActiveScene());
        }
    }

    void RopeEditSession::OnScenesWillRestore() {
        Abort(FindActiveScene());
    }

    void RopeEditSession::End() {
        _rope.Reset();
        _node = nullptr;
        _scene = nullptr;
    }

}  // namespace BECore
