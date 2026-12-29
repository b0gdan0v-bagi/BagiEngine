#pragma once

#include <BECore/Math/Quat.h>
#include <BECore/Math/Vec2.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Resource/AssetKind.h>
#include <BECore/Types/Types.h>
#include <BECore/UI/UIRectSpec.h>
#include <BECore/Utils/EnumUtils.h>
#include <Events/EventBase.h>
#include <Physics/ColliderHandles.h>
#include <Physics/Components/RopeComponent.h>
#include <Widgets/Viewport/GizmoGeometry.h>
#include <cstdint>

namespace BECore {

    class ColliderComponent;
    class Scene;
    class SceneNode;
    class UIElement;

    /// The viewport was clicked while it was in the Edit input mode (or with the one-off modifier held): the game got nothing, and the
    /// click is for the editor (to pick a node under it). Emitted once per press, in target pixels (the scene's own units, as the game
    /// would have got them); @p button is the ImGui index: 0 left, 1 right, 2 middle. @p modifiers are the keys held (bits kSelectionModifierCtrl, kSelectionModifierShift of
    /// SceneSelection.h): Ctrl toggles the picked node in the selection, Shift adds it. @p repeat: a plain left click where the plain left click before it landed, so the editor
    /// takes the node under the one that click gave.
    struct ViewportEditClickEvent : public EventBase<ViewportEditClickEvent> {
        BE_EVENT(ViewportEditClickEvent)
        BE_REFLECT_FIELD float x = 0.0f;
        BE_REFLECT_FIELD float y = 0.0f;
        BE_REFLECT_FIELD uint8_t button = 0;
        BE_REFLECT_FIELD uint32_t modifiers = 0;
        BE_REFLECT_FIELD bool repeat = false;

        ViewportEditClickEvent() = default;
        ViewportEditClickEvent(float clickX, float clickY, uint8_t clickButton, uint32_t clickModifiers = 0, bool clickRepeat = false)
            : x(clickX), y(clickY), button(clickButton), modifiers(clickModifiers), repeat(clickRepeat) {}
    };

    /// Delete or Backspace was pressed with the focus on the "Viewport" window in the Edit input mode: the editor deletes the selected nodes. Emitted outside the window's draw, which holds
    /// pointers to them
    struct ViewportDeleteRequestEvent : public EventBase<ViewportDeleteRequestEvent> {};

    /// Switches the viewport's outlines of the elements of the active scene whose text does not fit, a cut one too, with their tooltips; they show with every overlay of
    /// the toolbar off. A switch of the running editor and no stored preference: the String Table panel sends it while it is open with its box checked
    struct ViewportTextFitHighlightEvent : public EventBase<ViewportTextFitHighlightEvent> {
        BE_EVENT(ViewportTextFitHighlightEvent)
        BE_REFLECT_FIELD bool enabled = false;

        ViewportTextFitHighlightEvent() = default;
        explicit ViewportTextFitHighlightEvent(bool on) : enabled(on) {}
    };

    /// A left drag on empty space of the viewport in the Edit input mode ended: the editor selects the nodes the box touches. The corners are in target pixels (as
    /// ViewportEditClickEvent) and come in any order; @p modifiers as for the click (Ctrl or Shift: the nodes are added to the selection, none: they replace it).
    struct ViewportBoxSelectEvent : public EventBase<ViewportBoxSelectEvent> {
        BE_EVENT(ViewportBoxSelectEvent)
        BE_REFLECT_FIELD float x0 = 0.0f;
        BE_REFLECT_FIELD float y0 = 0.0f;
        BE_REFLECT_FIELD float x1 = 0.0f;
        BE_REFLECT_FIELD float y1 = 0.0f;
        BE_REFLECT_FIELD uint32_t modifiers = 0;

        ViewportBoxSelectEvent() = default;
        ViewportBoxSelectEvent(float boxX0, float boxY0, float boxX1, float boxY1, uint32_t boxModifiers = 0) : x0(boxX0), y0(boxY0), x1(boxX1), y1(boxY1), modifiers(boxModifiers) {}
    };

    /// A content file dragged from the editor (`AssetBrowser/AssetDrag.h`) was released over the viewport image, in either input mode: the game got nothing. Only the
    /// kinds a scene makes a node of (`MakesSceneNode`) are taken. @p x and @p y are in target pixels (as ViewportEditClickEvent), @p path is the file's virtual path.
    struct ViewportAssetDropEvent : public EventBase<ViewportAssetDropEvent> {
        BE_EVENT(ViewportAssetDropEvent)
        BE_REFLECT_FIELD AssetKind kind = AssetKind::None;
        BE_REFLECT_FIELD PoolString path;
        BE_REFLECT_FIELD float x = 0.0f;
        BE_REFLECT_FIELD float y = 0.0f;

        ViewportAssetDropEvent() = default;
        ViewportAssetDropEvent(AssetKind assetKind, PoolString assetPath, float dropX, float dropY) : kind(assetKind), path(assetPath), x(dropX), y(dropY) {}
    };

    /// The part of a gizmo drag that an event tells
    CORE_ENUM(NodeTransformEditPhase, uint8_t, Begin, Change, Commit, Cancel)

    /// The stored values of a node that a gizmo drag writes, the position and the rotation in its parent's space
    struct NodeGeometry {
        Vec2 position;
        Quat rotation;
        float degrees = 0.0f;  ///< what GetRotationDegrees() says of @c rotation
        Vec2 size;             ///< (0, 0) without a RectComponent, and so is the pivot
        Vec2 pivot;

        [[nodiscard]] constexpr bool operator==(const NodeGeometry&) const = default;
    };

    /// One node moved by a gizmo drag: its geometry before the drag and now, as the gizmo sees it (scene space) and as the node stores it
    struct NodeTransformEdit {
        SceneNode* node = nullptr;
        Gizmo::Item before;
        Gizmo::Item after;
        NodeGeometry storedBefore;
        NodeGeometry storedAfter;
    };

    /**
     * @brief A drag of the viewport's gizmo over the selected nodes: the hook for whoever records it (SceneEditorWidget makes it a step of the scene edit history)
     *
     * One drag is a @c Begin (the press, @c after equals @c before), a @c Change per frame in which the pointer moved, and then either a @c Commit (the release, only when
     * a node stores something else than at the press: the whole drag is one undo step) or a @c Cancel (Esc, a scene change, a node that died, the mode flipping to Play:
     * the nodes of @c edits already hold their @c storedBefore again, also in a scene that stopped being the active one, and @c after is the value that was undone; a node that is gone or whose
     * scene is no longer loaded has no entry; while ViewportDragsHeldBackEvent holds the scene the nodes keep what they hold). Emitted, not enqueued. The pointers and @c edits are valid for the
     * frame of the event only: a subscriber that keeps a drag copies the values and finds a node again through the tree before it writes to it.
     */
    struct NodeTransformEditEvent : public EventBase<NodeTransformEditEvent> {
        NodeTransformEditPhase phase = NodeTransformEditPhase::Begin;
        const Scene* scene = nullptr;
        Span<const NodeTransformEdit> edits;

        NodeTransformEditEvent() = default;
        NodeTransformEditEvent(NodeTransformEditPhase editPhase, const Scene* editScene, Span<const NodeTransformEdit> editEdits) : phase(editPhase), scene(editScene), edits(editEdits) {}
    };

    /**
     * @brief Whoever records the drags has taken back what they wrote into @c scene, for the time of a control client's call; null: that is over
     *
     * The values of before the drag are there already and the call writes over them, so a drag that ends meanwhile gives nothing back: it would take the call's writes.
     */
    struct ViewportDragsHeldBackEvent : public EventBase<ViewportDragsHeldBackEvent> {
        const Scene* scene = nullptr;  ///< compared only

        ViewportDragsHeldBackEvent() = default;
        explicit ViewportDragsHeldBackEvent(const Scene* heldScene) : scene(heldScene) {}
    };

    /// The part of a drag of a collider handle that an event tells
    CORE_ENUM(ColliderEditPhase, uint8_t, Begin, Change, Commit, Cancel)

    /**
     * @brief A drag of a handle of a collider in the viewport: the hook for whoever records it, as for NodeTransformEditEvent
     *
     * The phases as for NodeTransformEditEvent, with the stored sizes of the collider held by value: @c before those at the press, @c after those the collider holds now; at a
     * @c Cancel it holds @c before again and @c after is what was undone. Emitted, not enqueued. The pointers are valid for the frame of the event only, and are null on a
     * @c Cancel that finds the node or the collider gone or its scene no longer loaded; after a switch of the active scene they point into the scene left.
     */
    struct ColliderEditEvent : public EventBase<ColliderEditEvent> {
        ColliderEditPhase phase = ColliderEditPhase::Begin;
        const Scene* scene = nullptr;
        SceneNode* node = nullptr;
        ColliderComponent* component = nullptr;
        ColliderDimensions before;
        ColliderDimensions after;

        ColliderEditEvent() = default;
        ColliderEditEvent(ColliderEditPhase editPhase, const Scene* editScene, SceneNode* editNode, ColliderComponent* editComponent, const ColliderDimensions& sizesBefore,
                          const ColliderDimensions& sizesAfter)
            : phase(editPhase), scene(editScene), node(editNode), component(editComponent), before(sizesBefore), after(sizesAfter) {}
    };

    /// The part of a drag of the handle of a rope's pin that an event tells
    CORE_ENUM(RopeEditPhase, uint8_t, Begin, Change, Commit, Cancel)

    /**
     * @brief A drag of the handle of a rope's pin in the viewport: the hook for whoever records it, as for ColliderEditEvent
     *
     * The phases and the lifetime of the pointers as for ColliderEditEvent; @c before and @c after are the `offset` of the pin of @c end.
     */
    struct RopeEditEvent : public EventBase<RopeEditEvent> {
        RopeEditPhase phase = RopeEditPhase::Begin;
        const Scene* scene = nullptr;
        SceneNode* node = nullptr;
        RopeComponent* component = nullptr;
        RopeEnd end = RopeEnd::Start;
        Vec3 before;
        Vec3 after;

        RopeEditEvent() = default;
        RopeEditEvent(RopeEditPhase editPhase, const Scene* editScene, SceneNode* editNode, RopeComponent* editComponent, RopeEnd editEnd, const Vec3& offsetBefore, const Vec3& offsetAfter)
            : phase(editPhase), scene(editScene), node(editNode), component(editComponent), end(editEnd), before(offsetBefore), after(offsetAfter) {}
    };

    /// The part of a drag of a canvas element that an event tells
    CORE_ENUM(UIRectDragPhase, uint8_t, Begin, Change, Commit, Cancel)

    /**
     * @brief A drag of a canvas element's rect or anchors in the viewport: the hook for whoever records it, as for NodeTransformEditEvent
     *
     * The phases as for NodeTransformEditEvent, with the authored `style.rect` of the element held by value: @c Begin (the press; both specs are the start), a @c Change per frame in
     * which the spec differs from the last one (@c before the previous frame's, @c after this frame's), then a @c Commit (the release, only when the spec differs from the start: @c before
     * the spec at the press, @c after the final one) or a @c Cancel (Esc, a scene change, an element or node that is gone, the node locked, the mode flipping to Play: @c before the last
     * spec shown, @c after the start, which is the value the element has again). @c exact is false when the layout limits or the aspect ratio keep the spec of @c after from laying out
     * where the pointer wanted it. Emitted, not enqueued. The pointers are valid for the frame of the event only: a subscriber that keeps a drag copies the specs and finds the node and the
     * element again through the tree before it writes to them. @c node is null on a @c Cancel that finds the node gone or its scene no longer the active one.
     */
    struct UIRectDragEvent : public EventBase<UIRectDragEvent> {
        UIRectDragPhase phase = UIRectDragPhase::Begin;
        const Scene* scene = nullptr;
        const SceneNode* node = nullptr;
        const UIElement* element = nullptr;
        UIRectSpec before;
        UIRectSpec after;
        bool exact = true;

        UIRectDragEvent() = default;
        UIRectDragEvent(UIRectDragPhase dragPhase, const Scene* dragScene, const SceneNode* dragNode, const UIElement* dragElement, const UIRectSpec& specBefore, const UIRectSpec& specAfter,
                        bool specExact)
            : phase(dragPhase), scene(dragScene), node(dragNode), element(dragElement), before(specBefore), after(specAfter), exact(specExact) {}
    };

}  // namespace BECore
