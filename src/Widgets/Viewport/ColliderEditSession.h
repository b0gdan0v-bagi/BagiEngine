#pragma once

#include <BECore/Math/Vec2.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <Events/SubscriptionHolder.h>
#include <Physics/ColliderHandles.h>
#include <Widgets/Viewport/ViewportEvents.h>

namespace BECore {

    namespace SceneEvents {
        struct SceneNodeRemovingEvent;
        struct SceneStructureEditedEvent;
    }  // namespace SceneEvents

    class ColliderComponent;
    class Scene;
    class SceneNode;

    /**
     * @brief One drag of a collider handle: the writes into the collider's sizes and ColliderEditEvent. No ImGui.
     *
     * The contract of GizmoEditSession: every Update() counts from the sizes at the press, Finish() tells a @c Commit only when a stored size moved and a @c Cancel otherwise,
     * and Abort() gives the stored sizes back. Nothing is written before the node and its collider are found in the tree of the scene of the drag, and the drag ends at once when a
     * client's structural edit takes either away or the scenes are restored. A removal of the node through the edit history ends it ahead of
     * what the removal keeps for the undo, and a Play ahead of what it captures for its Stop.
     */
    class ColliderEditSession : public SubscriptionHolder {
    public:
        ColliderEditSession();
        ~ColliderEditSession() override;

        /**
         * @brief Starts a drag of @p handle of @p collider, pressed at @p point (scene units), and tells @c Begin
         *
         * What the press missed the handle by stays between the pointer and the handle. @p snapStep as ColliderDragOptions. False, and nothing started, while a drag is going
         * and where the collider has no such handle.
         */
        bool Begin(Scene& scene, ColliderComponent& collider, ColliderHandleId handle, Vec2 point, float snapStep);

        /// True while the drag can go on in @p activeScene: it is the scene of the drag, and the node is in its tree and holds the collider
        [[nodiscard]] bool CanContinue(Scene* activeScene) const;

        /// The pointer is at @p point; @p keepAspect as ColliderDragOptions. Writes the collider and tells @c Change when the sizes differ from the last. Back at the point of
        /// the press the sizes are those of the press
        void Update(Scene& scene, Vec2 point, bool keepAspect);

        /// The release
        void Finish(Scene& scene);

        /// Gives back the sizes of the press, when the collider is still in the scene of the drag (FindDragScene(): also after a switch of the active scene), and tells @c Cancel. Nothing for no drag
        void Abort(Scene* activeScene);

        [[nodiscard]] bool IsActive() const {
            return _collider != nullptr;
        }
        /// Of the drag that is going
        [[nodiscard]] ColliderHandleId GetHandle() const {
            return _handle;
        }
        /// The collider of the drag, null for none; to compare with, not to read
        [[nodiscard]] const ColliderComponent* GetCollider() const;

    private:
        void Emit(ColliderEditPhase phase, bool found);
        void OnSceneStructureEdited(const SceneEvents::SceneStructureEditedEvent& event);
        void OnSceneNodeRemoving(const SceneEvents::SceneNodeRemovingEvent& event);
        void OnScenesWillRestore();
        void OnScenesWillCapture();
        void End();

        const Scene* _scene = nullptr;  // compared with the active scene, never dereferenced
        SceneNode* _node = nullptr;     // dereferenced only once found in the tree
        // Held, so that no new component takes its address while the drag looks for it
        IntrusivePtr<ColliderComponent> _collider;
        ColliderHandleId _handle;
        ColliderDimensions _before;
        ColliderDimensions _after;
        Vec2 _press;
        Vec2 _grip;  // from the pointer to the handle
        float _snapStep = 0.0f;
    };

}  // namespace BECore
