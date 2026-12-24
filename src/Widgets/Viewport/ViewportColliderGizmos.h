#pragma once

#include <BECore/Math/Vec2.h>
#include <BECore/Types/Types.h>
#include <Physics/ColliderHandles.h>
#include <Physics/RopeHandles.h>
#include <Widgets/Viewport/ColliderEditSession.h>
#include <Widgets/Viewport/RopeEditSession.h>
#include <Widgets/Viewport/ViewportGizmos.h>

namespace BECore {

    class ColliderComponent;
    class RopeComponent;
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

    /// The handle of a pinned end of a rope, with whose it is
    struct ShownRopePin {
        RopeComponent* rope = nullptr;
        RopeHandle handle;
    };

    /// Fills @p shown (cleared first, its capacity kept) with the pin handles of the ropes of @p node; @p pathBuffer as of FindRopeHandles()
    void CollectRopePins(const SceneNode& node, Vector<ShownRopePin>& shown, String& pathBuffer);

    /// The pin of @p shown nearest to @p point and no farther than @p radius (scene units); of equally near ones the later, which is drawn on top
    [[nodiscard]] Optional<ShownRopePin> PickRopePin(Span<const ShownRopePin> shown, Vec2 point, float radius);

    /// Fills @p shown (cleared first, its capacity kept) with the colliders of @p node that have handles, in the order of the node
    void CollectColliderOutlines(const SceneNode& node, Vector<ShownCollider>& shown);

    /// The handle of @p shown nearest to @p point and no farther than @p radius (scene units); of equally near ones that of the later collider, which is drawn on top
    [[nodiscard]] Optional<ColliderHandlePick> PickColliderHandle(Span<const ShownCollider> shown, Vec2 point, float radius);

    /**
     * @brief The Collider tool of the viewport: the outline and the handles of every resizable collider of the primary selected node, the handles of the
     * pinned ends of its ropes, and the drag of one
     *
     * The ImGui layer over ColliderEditSession and RopeEditSession, with the manners of ViewportGizmos: it draws nothing under another tool, one line with the reason when it has no handles to show
     * in Edit (no selection, a locked node, nothing with handles), and a drag ends at the release,
     * on Esc, or when it cannot go on (another tool, the input mode left Edit, another scene, a node or collider that is gone, AbortDrag()). A drag snaps its size by the
     * Position switch and step as they were at the press, which Ctrl flips. A pin handle is drawn over the collider handles and takes the press before them.
     */
    class ViewportColliderGizmos {
    public:
        /// One frame, from the context of the node gizmo. @return true when the left press of this frame was taken (it is not an edit click)
        bool Update(const ViewportGizmoContext& context);

        /// Ends a drag in progress as a Cancel. Safe to call with no drag; the session does not do it by itself when it dies
        void AbortDrag(Scene* activeScene);

        /// The line the last Update() drew in place of the handles, empty when it drew none
        [[nodiscard]] StringView GetNotice() const {
            return _notice;
        }

        [[nodiscard]] bool IsDragging() const {
            return _session.IsActive() || _ropeSession.IsActive();
        }

    private:
        /// What the tool shows of @p node, with the handle under the pointer or being dragged highlighted
        void Draw(const ViewportGizmoContext& context, const SceneNode& node, const ColliderComponent* collider, ColliderHandleId handle, const RopeComponent* rope, RopeEnd end);

        ColliderEditSession _session;
        RopeEditSession _ropeSession;
        SceneNode* _dragNode = nullptr;  // of the drag; dereferenced only after its session found it in the tree
        ViewportDragLatch _latch;        // of the drag: no size is written before the pointer moves
        Vector<ShownCollider> _shown;    // of this frame
        Vector<ShownRopePin> _pins;      // of this frame
        String _pathBuffer;
        StringView _notice;  // a literal
    };

}  // namespace BECore
