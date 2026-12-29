#include "SceneDragRecorder.h"

#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/Components/RectComponent.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/ScenePick.h>
#include <BECore/UI/UICanvasComponent.h>
#include <Physics/Components/ColliderComponent.h>
#include <Widgets/Feedback/TouchHighlights.h>
#include <Widgets/RemoteEditor/RemoteSessionRegistry.h>
#include <Widgets/SceneEditor/HierarchyModel.h>
#include <Widgets/Viewport/ViewportDragScene.h>

namespace BECore {

    namespace {
        /// What holds the steps of the local scene
        SceneEditHistory& History() {
            return CoreManager::GetSceneEditHistory();
        }

        bool IsRemote() {
            return RemoteSessionRegistry::GetInstance().GetRemote() != nullptr;
        }

        /// The drag may be of a scene that was left by a switch, which still gets back what a step wrote under it
        void CancelDragEdit(const Scene* dragged, SceneEditCapture& capture) {
            if (Scene* const scene = FindDragScene(CoreManager::FindActiveScene(), dragged)) {
                History().CancelEdit(*scene, capture);
            }
            capture.Release();
        }

        /// What the history calls the step of a gizmo drag over @p edits, which is not empty
        String TransformStepLabel(Span<const NodeTransformEdit> edits) {
            if (edits.size() == 1) {
                return "Transform {}"_format(edits.front().node->GetName().CStr());
            }
            return "Transform {} nodes"_format(edits.size());
        }

        /// A drag of a collider handle is the user's edit of the sizes it changed, so their marks go
        void DismissResizedFieldMarks(const ColliderEditEvent& event) {
            const ColliderDimensions& before = event.before;
            const ColliderDimensions& after = event.after;
            const struct {
                StringView name;
                bool changed;
            } fields[] = {{"size", before.size != after.size}, {"radius", before.radius != after.radius}, {"height", before.height != after.height}};
            for (const auto& field : fields) {
                if (field.changed) {
                    TouchHighlights::GetInstance().Dismiss(event.node->GetRuntimeId(), event.component->GetTypeMeta().typeName, field.name);
                }
            }
        }

        /// A drag of the gizmo is the user's edit of the fields it moved, so their marks go
        void DismissMovedFieldMarks(const NodeTransformEdit& edit) {
            const IComponent* const transform = edit.node->FindTransform();
            if (transform == nullptr) {
                return;
            }
            const IComponent* const rect = edit.node->FindRect();
            const NodeGeometry& before = edit.storedBefore;
            const NodeGeometry& after = edit.storedAfter;
            struct MovedField {
                const IComponent* holder;
                StringView name;
                bool moved;
            };
            const MovedField fields[] = {{transform, "x", before.position.x != after.position.x},
                                         {transform, "y", before.position.y != after.position.y},
                                         {rect, "width", before.size.x != after.size.x},
                                         {rect, "height", before.size.y != after.size.y},
                                         {transform, "rotation", before.rotation != after.rotation}};
            for (const MovedField& field : fields) {
                if (field.holder != nullptr && field.moved) {
                    TouchHighlights::GetInstance().Dismiss(edit.node->GetRuntimeId(), field.holder->GetTypeMeta().typeName, field.name);
                }
            }
        }
    }  // namespace

    void SceneDragRecorder::OnTransformEdit(const NodeTransformEditEvent& event) {
        Scene* const scene = CoreManager::FindActiveScene();
        const bool local = scene != nullptr && scene == event.scene && !IsRemote();
        switch (event.phase) {
            case NodeTransformEditPhase::Begin:
                if (local) {
                    // Both components of a node's geometry: the gizmo writes the size and the pivot into the rect of a node that has one
                    Vector<IComponent*> geometry;
                    geometry.reserve(event.edits.size() * 2);
                    for (const NodeTransformEdit& edit : event.edits) {
                        // No file holds such a node, so its drag is no step, as a control client's write of it is none
                        if (HierarchyModel::IsRefusedAsGenerated(*edit.node)) {
                            continue;
                        }
                        if (TransformComponent* const transform = edit.node->FindTransform()) {
                            geometry.push_back(transform);
                        }
                        if (RectComponent* const rect = edit.node->FindRect()) {
                            geometry.push_back(rect);
                        }
                    }
                    History().BeginEdit(*scene, _gizmoCapture, geometry);
                }
                break;
            case NodeTransformEditPhase::Change:
                break;
            case NodeTransformEditPhase::Commit:
                if (local && !event.edits.empty()) {
                    History().CommitEdit(*scene, _gizmoCapture, TransformStepLabel(event.edits));
                    for (const NodeTransformEdit& edit : event.edits) {
                        DismissMovedFieldMarks(edit);
                    }
                }
                _gizmoCapture.Release();
                break;
            case NodeTransformEditPhase::Cancel:
                CancelDragEdit(event.scene, _gizmoCapture);
                break;
        }
    }

    void SceneDragRecorder::OnColliderEdit(const ColliderEditEvent& event) {
        Scene* const scene = CoreManager::FindActiveScene();
        const bool local = scene != nullptr && scene == event.scene && event.component != nullptr && !IsRemote();
        switch (event.phase) {
            case ColliderEditPhase::Begin:
                if (local && !HierarchyModel::IsRefusedAsGenerated(*event.node)) {
                    IComponent* const edited[] = {event.component};
                    History().BeginEdit(*scene, _colliderCapture, edited);
                }
                break;
            case ColliderEditPhase::Change:
                break;
            case ColliderEditPhase::Commit:
                if (local) {
                    History().CommitEdit(*scene, _colliderCapture, "Resize the collider of {}"_format(event.node->GetName().CStr()));
                    DismissResizedFieldMarks(event);
                }
                _colliderCapture.Release();
                break;
            case ColliderEditPhase::Cancel:
                CancelDragEdit(event.scene, _colliderCapture);
                break;
        }
    }

    void SceneDragRecorder::OnRopeEdit(const RopeEditEvent& event) {
        Scene* const scene = CoreManager::FindActiveScene();
        const bool local = scene != nullptr && scene == event.scene && event.component != nullptr && !IsRemote();
        switch (event.phase) {
            case RopeEditPhase::Begin:
                if (local && !HierarchyModel::IsRefusedAsGenerated(*event.node)) {
                    IComponent* const edited[] = {event.component};
                    History().BeginEdit(*scene, _ropeCapture, edited);
                }
                break;
            case RopeEditPhase::Change:
                break;
            case RopeEditPhase::Commit:
                if (local) {
                    History().CommitEdit(*scene, _ropeCapture, "Move a rope pin of {}"_format(event.node->GetName().CStr()));
                    TouchHighlights::GetInstance().Dismiss(event.node->GetRuntimeId(), event.component->GetTypeMeta().typeName, event.end == RopeEnd::Start ? "start" : "end");
                }
                _ropeCapture.Release();
                break;
            case RopeEditPhase::Cancel:
                CancelDragEdit(event.scene, _ropeCapture);
                break;
        }
    }

    IntrusivePtr<UIElement> SceneDragRecorder::OnUIRectDrag(const UIRectDragEvent& event) {
        // A Cancel is taken all the same: the drag has written its start values back here
        if (IsRemote() && event.phase != UIRectDragPhase::Cancel) {
            _rectCapture.Release();
            return {};
        }
        // The node is alive in the active scene at Begin and Commit (the session ends a drag that lost it)
        Scene* const scene = CoreManager::FindActiveScene();
        SceneNode* const node = scene != nullptr && scene == event.scene ? HierarchyModel::FindNode(scene->GetRootNode(), event.node) : nullptr;
        const IntrusivePtr<UICanvasComponent> canvas = node != nullptr ? node->GetComponent<UICanvasComponent>() : IntrusivePtr<UICanvasComponent>();
        IntrusivePtr<UIElement> noted;
        switch (event.phase) {
            case UIRectDragPhase::Begin:
                if (canvas && !HierarchyModel::IsRefusedAsGenerated(*node)) {
                    IComponent* const edited[] = {canvas.Get()};
                    History().BeginEdit(*scene, _rectCapture, edited);
                }
                break;
            case UIRectDragPhase::Change:
                break;
            case UIRectDragPhase::Commit:
                // The element is found in its canvas by pointer, never dereferenced before
                if (UIElement* const element = canvas ? ScenePick::FindElement(*canvas, event.element) : nullptr) {
                    History().CommitEdit(*scene, _rectCapture, "Edit the rect of {}"_format(element->name.CStr()));
                    if (!HierarchyModel::IsRefusedAsGenerated(*node)) {
                        noted = element;
                    }
                    TouchHighlights::GetInstance().Dismiss(node->GetRuntimeId(), canvas->GetTypeMeta().typeName, kCanvasElementsField);
                }
                _rectCapture.Release();
                break;
            case UIRectDragPhase::Cancel:
                CancelDragEdit(event.scene, _rectCapture);
                break;
        }
        return noted;
    }

    bool SceneDragRecorder::IsOpen() const {
        return _gizmoCapture.IsOpen() || _rectCapture.IsOpen() || _colliderCapture.IsOpen() || _ropeCapture.IsOpen();
    }

    void SceneDragRecorder::Suspend(Scene& scene) {
        if (_heldBack != nullptr) {
            return;
        }
        for (SceneEditCapture* const capture : {&_gizmoCapture, &_rectCapture, &_colliderCapture, &_ropeCapture}) {
            History().SuspendEdit(scene, *capture);
        }
    }

    void SceneDragRecorder::Rebase(Scene& scene) {
        if (_heldBack != nullptr) {
            return;
        }
        for (SceneEditCapture* const capture : {&_gizmoCapture, &_rectCapture, &_colliderCapture, &_ropeCapture}) {
            History().RebaseEdit(scene, *capture);
        }
    }

    void SceneDragRecorder::HoldBack(Scene& scene) {
        if (IsOpen()) {
            Suspend(scene);
            _heldBack = &scene;
            ViewportDragsHeldBackEvent::Emit(&scene);
        }
    }

    void SceneDragRecorder::PutBack(Scene* active) {
        const Scene* const held = eastl::exchange(_heldBack, nullptr);
        if (held != nullptr) {
            ViewportDragsHeldBackEvent::Emit(nullptr);
        }
        if (active != nullptr && active == held && History().IsBoundTo(*active)) {
            Rebase(*active);
        }
    }

    void SceneDragRecorder::Release() {
        _gizmoCapture.Release();
        _rectCapture.Release();
        _colliderCapture.Release();
        _ropeCapture.Release();
    }

}  // namespace BECore
