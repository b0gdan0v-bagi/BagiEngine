#pragma once

#include <BECore/Math/Vec2.h>
#include <BECore/Types/Types.h>
#include <Physics/ColliderHandles.h>
#include <Widgets/Viewport/ColliderEditSession.h>
#include <Widgets/Viewport/ViewportGizmos.h>

namespace BECore {

    class ColliderComponent;
    class Scene;
    class SceneNode;

    /// A collider that has handles, with where they are
    struct ShownCollider {
        ColliderComponent* collider = nullptr;
        ColliderOutline outline;
    };

    struct ColliderHandlePick {
        ColliderComponent* collider = nullptr;
        ColliderHandleId handle;
    };

    /// Fills @p shown (cleared first, its capacity kept) with the colliders of @p node that have handles, in the order of the node
    void CollectColliderOutlines(const SceneNode& node, Vector<ShownCollider>& shown);

    /// The handle of @p shown nearest to @p point and no farther than @p radius (scene units); of equally near ones that of the later collider, which is drawn on top
    [[nodiscard]] Optional<ColliderHandlePick> PickColliderHandle(Span<const ShownCollider> shown, Vec2 point, float radius);

    /**
     * @brief The Collider tool of the viewport: the outline and the handles of every resizable collider of the primary selected node, and the drag of one
     *
     * The ImGui layer over ColliderEditSession, with the manners of ViewportGizmos: it draws nothing under another tool or on a locked node, and a drag ends at the release,
     * on Esc, or when it cannot go on (another tool, the input mode left Edit, another scene, a node or collider that is gone, AbortDrag()). A drag snaps its size by the
     * Position switch and step as they were at the press, which Ctrl flips.
     */
    class ViewportColliderGizmos {
    public:
        /// One frame, from the context of the node gizmo. @return true when the left press of this frame was taken (it is not an edit click)
        bool Update(const ViewportGizmoContext& context);

        /// Ends a drag in progress as a Cancel. Safe to call with no drag; the session does not do it by itself when it dies
        void AbortDrag(Scene* activeScene);

        [[nodiscard]] bool IsDragging() const {
            return _session.IsActive();
        }

    private:
        ColliderEditSession _session;
        SceneNode* _dragNode = nullptr;  // of the drag; dereferenced only after the session found it in the tree
        Vector<ShownCollider> _shown;    // of this frame
    };

}  // namespace BECore
