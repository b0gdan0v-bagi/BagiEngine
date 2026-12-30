#pragma once

#include <BECore/Math/Rect.h>
#include <BECore/Math/Vec2.h>
#include <BECore/Scene/ScenePick.h>
#include <BECore/Types/Types.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/Viewport/GizmoDrag.h>
#include <Widgets/Viewport/ViewportCamera.h>
#include <Widgets/Viewport/ViewportEvents.h>
#include <Widgets/Viewport/ViewportInput.h>
#include <Widgets/Viewport/ViewportToolbarState.h>
#include <imgui.h>

namespace BECore {

    namespace SceneEvents {
        struct SceneComponentRemovingEvent;
        struct SceneNodeRemovingEvent;
        struct SceneStructureEditedEvent;
    }  // namespace SceneEvents

    class Scene;
    class SceneNode;
    struct ViewTransform;

    /**
     * @brief Where the viewport's image is on the screen this frame, with the editor camera applied.
     *
     * Everything drawn or read in target pixels (the pixels of the render output) goes through it. @c imageMin and @c imageMax are the panel the unzoomed image takes: the clip rect
     * of everything the viewport draws and the hit area of the image. The target itself is drawn from @c origin to @c end.
     */
    struct ViewportFrame {
        ImVec2 imageMin;
        ImVec2 imageMax;
        ImVec2 origin;       ///< the screen position of target pixel (0, 0)
        ImVec2 end;          ///< the screen position of the far corner of the target
        float scale = 1.0f;  ///< screen units per target pixel

        [[nodiscard]] ImVec2 ToScreen(Vec2 target) const {
            return {origin.x + target.x * scale, origin.y + target.y * scale};
        }

        /// The screen positions of the left top and the right bottom corner of @p target, a rect in target pixels
        [[nodiscard]] Pair<ImVec2, ImVec2> ToScreenCorners(const Rect& target) const {
            return {ToScreen({target.x, target.y}), ToScreen({target.x + target.w, target.y + target.h})};
        }

        [[nodiscard]] Vec2 ToTarget(const ImVec2& screen) const {
            return {(screen.x - origin.x) / scale, (screen.y - origin.y) / scale};
        }
    };

    /// The frame of the image when @p camera looks at it: the panel is at @p panelMin and @p panelSize on the screen, the target is @p targetSize pixels and fits the panel at @p baseZoom
    [[nodiscard]] ViewportFrame MakeViewportFrame(const ViewportCamera& camera, const ImVec2& panelMin, const ImVec2& panelSize, const ImVec2& targetSize, float baseZoom);

    /// The geometry of @p node as a gizmo item, in scene space; a default item for a node without a TransformComponent
    [[nodiscard]] Gizmo::Item ItemOf(const SceneNode& node);

    /// What @p node stores of its geometry; default values for a node without a TransformComponent
    [[nodiscard]] NodeGeometry GeometryOf(const SceneNode& node);

    /// Gives @p node the values @p geometry to the bit, where a way there through scene space would round
    void RestoreGeometry(SceneNode& node, const NodeGeometry& geometry);

    /**
     * @brief Moves @p node to @p item: what differs from ItemOf(node) goes back through the map of the node's parent into the node's own values
     *
     * The position and the rotation go into the TransformComponent, the size (divided by the scale the scene sees) and the pivot into the
     * RectComponent, which a node may not have; the node's scale stays. Under no transformed node and with a scale of 1 the item's numbers are
     * written as they are. Under a mirrored parent a turn changes its sign. Nothing is written for a node without a TransformComponent, and under
     * a parent that flattens its space, from which the scene has no way back.
     */
    void ApplyItem(SceneNode& node, const Gizmo::Item& item);

    /// True when the gizmo may move @p node: it has a TransformComponent and the editor has not locked it. A canvas-only node has no gizmo, nor has a
    /// spatial node without a RectComponent: a drag in the XY plane of the scene would move it where its 3D camera need not show it
    [[nodiscard]] bool IsMovable(const SceneNode& node);

    /// The movable nodes of @p live with their geometry as items, in its order. A node below another movable one of @p live is left out: it moves with that one.
    /// @p live holds nodes known to be alive in the tree (HierarchyModel::ResolveLive confirms them once per frame): they are dereferenced here. The vectors are
    /// cleared first and keep their capacity
    void CollectMovable(Span<SceneNode* const> live, Vector<SceneNode*>& nodes, Vector<Gizmo::Item>& items);

    /// Writes @p items into @p nodes (the same order), which must be alive in the active scene (GizmoEditSession confirms it). Nothing is written, and false returned,
    /// when a node has no transform or the sizes differ
    bool WriteItems(Span<SceneNode* const> nodes, Span<const Gizmo::Item> items);

    /// The bounds, in target pixels, of the outlines (ScenePick::SelectionOutlines) of the nodes of @p live, which are alive in @p scene (HierarchyModel::ResolveLive); false when there is none
    [[nodiscard]] bool SelectionBounds(Scene& scene, Span<SceneNode* const> live, Rect& bounds);

    /// True when @p key went down in this frame, the current window (the Viewport) is focused or hovered or the Scene Editor or a child of it has the focus, and no text is being typed or modifier
    /// key held (a bare letter is never a hotkey of the command table, so the viewport reads it itself)
    [[nodiscard]] bool ViewportKeyPressed(ImGuiKey key);

    /// True when Delete or Backspace (a Mac laptop has no forward Delete) went down in this frame with no modifier held, no text being typed and the left button up, as a drag holds it. Whose
    /// focus counts is the caller's to ask
    [[nodiscard]] bool DeleteKeyPressed();

    /// Draws @p text in the bottom-left corner of the image, the line that says why something is not to be had there; @p row counts the lines below it, so that two never overlap
    void DrawViewportNotice(const ViewportFrame& frame, const char* text, int row);

    /// ViewportDragLatch::Follow() with the pointer of this frame. False, with @p latch left as it was, while ImGui has no pointer (after a lost focus): its position is no point then, so a drag
    /// takes it only after a true
    [[nodiscard]] bool FollowPointer(ViewportDragLatch& latch);

    /**
     * @brief The pan of the editor camera by the pointer: the middle button, or the left one with Space held. The wheel zooms about the pointer.
     *
     * A pan that has begun follows the button to its release even when the pointer leaves the image. ImGui only.
     */
    class ViewportCameraInput {
    public:
        /// One frame. @p enabled is false unless the Edit target owns the pointer; @p wheelTaken: something else took this frame's wheel turn.
        /// @return true on the frame a pan began: that press is not an edit click
        bool Update(ViewportCamera& camera, const Rect& panel, float baseZoom, bool hovered, bool enabled, bool wheelTaken);

        [[nodiscard]] bool IsPanning() const {
            return _panning;
        }

        void Cancel() {
            _panning = false;
        }

    private:
        bool _panning = false;
        int _button = 0;
    };

    /// What ViewportGizmos::Update() needs to know about this frame
    struct ViewportGizmoContext {
        Scene* scene = nullptr;            ///< the active scene
        Span<SceneNode* const> selection;  ///< the selected nodes confirmed alive in @c scene this frame (HierarchyModel::ResolveLive), the primary last
        const ViewportFrame* frame = nullptr;
        bool editMode = false;           ///< the input mode is Edit: a drag in progress ends cleanly when it is not
        bool enabled = false;            ///< the Edit target owns the pointer and no pan is going: the gizmo is drawn and a press may grab a handle
        bool hovered = false;            ///< the pointer is over the image
        ViewportGizmoSettings settings;  ///< the tool, the space and the snap the toolbar holds this frame
        int noticeRow = 0;               ///< the lines DrawViewportNotice already drew in this frame
        bool directPointer = false;      ///< a mouse or a pen, not a finger: a press may drag a node by its body, and one that did not move may still be a click
        bool repeat = false;             ///< a plain click at the pointer would repeat the one before (ViewportEditClickEvent::repeat)
    };

    /// The scene point under the screen position @p screen
    [[nodiscard]] Vec2 ScenePointOf(const ViewportGizmoContext& context, const ImVec2& screen);

    /// How many scene units one screen unit is, through the scale of the view and of the frame
    [[nodiscard]] float UnitsPerScreenPixel(const ViewportGizmoContext& context);

    /// A scene point on the screen: the view of the scene takes it to the render output, the frame to the screen
    [[nodiscard]] ImVec2 SceneToScreen(const ViewportFrame& frame, const ViewTransform& view, Vec2 point);

    /// The square of a handle that sits at @p screen; @p highlighted: under the pointer or being dragged
    void DrawGizmoHandle(ImDrawList& drawList, const ImVec2& screen, bool highlighted);

    /**
     * @brief One drag of the gizmo over live nodes: the writes into the nodes' geometry and NodeTransformEditEvent. No ImGui.
     *
     * Begin() takes the nodes and their items (CollectMovable) and tells @c Begin; Update() writes the result of the pointer into the nodes, counted from what they stored at
     * the press, and tells @c Change in a call where something differs from the last one; Finish() ends at the release with a @c Commit when a stored value moved and with a
     * @c Cancel when none did, so a subscriber always gets an end; Abort() gives the nodes their stored start values back and tells @c Cancel. The session keeps raw node pointers and a node is never
     * touched before it is found in the tree of the scene of the drag, so a node deleted by anything else ends the drag (CanContinue()) instead of being written to. A switch of the active scene
     * ends the drag too, and the scene left gets the start values back; a scene that is no longer loaded has nothing to give back, and its @c Cancel carries no edits. A client's structural edit
     * (SceneEvents::SceneStructureEditedEvent) that takes a node or its transform away aborts the drag at once, and so does a restore of the scenes (ScenesWillRestoreEvent), after which the session
     * keeps no node. A removal of a node, or of the transform or the rect of one, through the edit history ends the drag ahead of what the removal keeps for the undo, and a Play
     * ahead of what it captures for its Stop.
     */
    class GizmoEditSession : public SubscriptionHolder {
    public:
        GizmoEditSession();

        /// Starts the drag and tells @c Begin. False (nothing started) for no nodes, mismatched sizes or Handle::None
        bool Begin(Scene& scene, Span<SceneNode* const> nodes, Span<const Gizmo::Item> items, Gizmo::Tool tool, Gizmo::Space space, Gizmo::Handle handle, Vec2 point, const Gizmo::SnapSettings& snap);

        /// True while the drag can go on in @p activeScene: it is the scene of the drag and every node is still in its tree and has its transform. One walk of the tree; the Update() that
        /// follows relies on it instead of walking again
        [[nodiscard]] bool CanContinue(Scene* activeScene);

        /// The pointer is at @p point (scene units); @p snapModifier flips the snap switches, @p keepAspect keeps the aspect of a scale. Writes the nodes and tells @c Change when the result differs
        /// from the last
        void Update(Scene& scene, Vec2 point, bool snapModifier, bool keepAspect);

        /// The release: @c Commit when a node stores something other than at the start, otherwise a @c Cancel
        void Finish(Scene& scene);

        /// Gives back the start values (to the nodes that are still in the tree of the scene of the drag, FindDragScene(); none while ViewportDragsHeldBackEvent holds that
        /// scene) and tells @c Cancel. Nothing for no drag
        void Abort(Scene* activeScene);

        [[nodiscard]] bool IsActive() const {
            return _drag.IsActive();
        }

        [[nodiscard]] Gizmo::Handle GetHandle() const {
            return _handle;
        }

        /// The items of the last Update() (the start values before the first one)
        [[nodiscard]] Span<const Gizmo::Item> Current() const {
            return _drag.Current();
        }

    private:
        void Emit(NodeTransformEditPhase phase) const;
        void OnSceneStructureEdited(const SceneEvents::SceneStructureEditedEvent& event);
        void OnSceneNodeRemoving(const SceneEvents::SceneNodeRemovingEvent& event);
        void OnSceneComponentRemoving(const SceneEvents::SceneComponentRemovingEvent& event);
        void OnScenesWillRestore();
        void OnScenesWillCapture();
        void OnDragsHeldBack(const ViewportDragsHeldBackEvent& event);

        // One walk of the tree of @p scene: every node of the drag is in it and still has a transform
        bool ConfirmNodes(Scene& scene);

        Gizmo::GizmoDrag _drag;
        Gizmo::Handle _handle = Gizmo::Handle::None;
        const Scene* _scene = nullptr;     // compared with the active scene, never dereferenced
        const Scene* _heldBack = nullptr;  // of the last ViewportDragsHeldBackEvent, only compared
        Vector<SceneNode*> _nodes;
        Vector<NodeTransformEdit> _edits;  // the nodes with their start and current values
        Vector<SceneNode*> _alive;         // scratch of ConfirmNodes
        HashSet<const SceneNode*> _missing;
        bool _confirmed = false;  // CanContinue() said yes since the last Update(): the next Update() writes without a walk of its own
    };

    /**
     * @brief The gizmo of the viewport over the selected nodes: the keys, the drawing, and the drag that moves, turns or scales them.
     *
     * The maths are Gizmo::GizmoDrag and GizmoGeometry, the writes and the events are GizmoEditSession; this is the ImGui layer: it hit-tests, draws, starts a drag on a press and
     * ends it at the release, on Esc, or when the session cannot go on (another scene, a node that is gone, the input mode left Edit, AbortDrag()). It holds no choice: the tool,
     * the space and the snap belong to the toolbar's model (`IViewportToolbar`), which draws their buttons; a drag takes the snap at its press. No drag writes before the pointer
     * has moved (ViewportDragLatch).
     *
     * **The body drag** (Translate, a mouse or a pen, no Ctrl or Shift, no handle under the pointer). A press on the selection, meaning that the topmost node under it is selected or
     * that it repeats the click before and the primary lies under it, is taken: moving drags the selection as the Free handle does, and a release that never moved is the click after
     * all (GetStillClick()). A press on another node is not taken, so it selects that node at once; moving drags it once the selection holds it. A canvas element, a locked node and
     * a node without a transform are pressed as if there were no body drag.
     */
    class ViewportGizmos {
    public:
        /// Reads W / E / R / C / X while the Viewport window has the keys and hands the tool or the space to @p toolbar; nothing while a drag is going
        void ReadKeys(IViewportToolbar& toolbar) const;

        /// One frame: continues or ends a drag, otherwise hit-tests, draws, and starts a drag on a press. @return true when the left press of this frame was taken (it is not an edit click)
        bool Update(const ViewportGizmoContext& context);

        /// Ends a drag in progress as a Cancel (GizmoEditSession::Abort()). Safe to call with no drag
        void AbortDrag(Scene* activeScene);

        [[nodiscard]] bool IsDragging() const {
            return _session.IsActive();
        }

        /// The click that the last Update() owes: where, in target pixels, a press it had taken was let go without moving
        [[nodiscard]] Optional<Vec2> GetStillClick() const {
            return _stillClick;
        }

    private:
        /// What is kept of a held left press, from the press to its release
        struct Press {
            const Scene* scene = nullptr;    ///< compared only
            uint64_t node = 0;               ///< the runtime id of the node whose body drag waits; 0 once a drag is the session's, as for a press on a handle
            bool owesClick = false;          ///< the press was kept from the click: one that never moves is sent as it at the release
            Vec2 target;                     ///< target pixels, where the click is
            Vec2 point;                      ///< scene units, where the body drag starts
            ViewportGizmoSettings settings;  ///< of the press, for the body drag
        };

        /// Keeps the press, when it is one on a node's body that may drag it. @return true when it is taken: it is no edit click
        bool PressBody(const ViewportGizmoContext& context);
        /// The node a body drag would hold under @p press, and whether its press is on the selection
        [[nodiscard]] Pair<const SceneNode*, bool> FindGrabbed(const ViewportGizmoContext& context, Vec2 press);
        /// Starts the body drag once the pointer has moved and the pressed node is selected, and lets a press go that ended without one
        void StepPress(const ViewportGizmoContext& context);
        /// The frames of a drag after its press: the writes, the release and the ways it is called off
        void StepDrag(const ViewportGizmoContext& context);
        void Draw(const ViewportGizmoContext& context, const Gizmo::Frame& gizmoFrame, float unitsPerScreenPixel) const;

        GizmoEditSession _session;
        Gizmo::Handle _hover = Gizmo::Handle::None;
        Vector<SceneNode*> _nodes;  // the movable selected nodes of the last hit test
        Vector<Gizmo::Item> _items;
        Vector<ScenePick::Hit> _hits;  // what lies under a body press, kept for its capacity
        Optional<Press> _press;
        ViewportDragLatch _latch;  // of the press
        Optional<Vec2> _stillClick;
    };

    /// The rubber band: a left drag that began on empty ground of the image ends in a ViewportBoxSelectEvent. The press itself already went out as an edit click (it cleared the selection), so a drag
    /// shorter than kBoxSelectMinDrag is just that click
    class ViewportBoxSelect {
    public:
        /// One frame. @p enabled is true while the Edit target owns the pointer and no pan or gizmo drag is going; @p pressTaken: a gizmo took this frame's press
        void Update(const ViewportFrame& frame, Scene* scene, bool enabled, bool hovered, bool pressTaken);

        void Cancel() {
            _active = false;
        }

        [[nodiscard]] bool IsActive() const {
            return _active;
        }

    private:
        bool _active = false;
        ImVec2 _startScreen;
        Vec2 _startTarget;
    };

}  // namespace BECore
