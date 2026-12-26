#pragma once

#include <Events/EventBase.h>

namespace BECore {

    class Scene;
    class SceneNode;
    class UIElement;

    /**
     * @brief The node selected in the scene editor changed (a click in the hierarchy, a delete that cleared it, a request to reveal a node, a scene change)
     *
     * Sent by SceneEditorWidget once per change, never every frame. @c node is null when nothing is selected. The pointers are for comparing and for looking
     * up: they are valid for the frame of the event only (a deleted node or a replaced scene leaves them dangling), so a subscriber that keeps one must reset
     * it on the next event. Emitted, not enqueued: a handler runs inside the frame.
     */
    struct SceneNodeSelectedEvent : public EventBase<SceneNodeSelectedEvent> {
        const Scene* scene = nullptr;
        const SceneNode* node = nullptr;

        SceneNodeSelectedEvent() = default;
        SceneNodeSelectedEvent(const Scene* s, const SceneNode* n) : scene(s), node(n) {}
    };

    /**
     * @brief The set of selected nodes changed (a click or a box in the viewport, a Ctrl+click in the hierarchy, a node that died, a scene change)
     *
     * Sent by SceneEditorWidget once per change, with SceneNodeSelectedEvent when the primary node differs too. @c nodes is the editor's own list in selection order, the last
     * one is the primary (the node the inspector shows); empty for none. It is valid for the frame of the event only, as the pointers of SceneNodeSelectedEvent.
     */
    struct SceneSelectionChangedEvent : public EventBase<SceneSelectionChangedEvent> {
        const Scene* scene = nullptr;
        Span<SceneNode* const> nodes;

        SceneSelectionChangedEvent() = default;
        SceneSelectionChangedEvent(const Scene* s, Span<SceneNode* const> n) : scene(s), nodes(n) {}
    };

    /**
     * @brief Asks the scene editor to select a node and show it in the hierarchy
     *
     * SceneEditorWidget answers only for a node that is alive in the tree of the active scene (it walks the tree, so a stale pointer is never dereferenced);
     * anything else is ignored. The node becomes the selection, its ancestors open, the row scrolls into view and a search filter that hides it is cleared.
     * A locked node can be revealed; it stays read-only. With @c showEditor false the scene editor is neither opened nor brought to the front: it
     * selects and announces the node also while its window is closed.
     */
    struct SelectSceneNodeRequestEvent : public EventBase<SelectSceneNodeRequestEvent> {
        const Scene* scene = nullptr;
        const SceneNode* node = nullptr;
        bool showEditor = true;

        SelectSceneNodeRequestEvent() = default;
        SelectSceneNodeRequestEvent(const Scene* s, const SceneNode* n, bool show = true) : scene(s), node(n), showEditor(show) {}
    };

    /**
     * @brief Something other than the scene editor changed the scene outside the edit history, so no step takes the change back: the scene editor marks it unsaved
     *
     * SceneEditorWidget acts only when @c scene is the active scene. Emitted, not enqueued.
     */
    struct SceneEditedEvent : public EventBase<SceneEditedEvent> {
        const Scene* scene = nullptr;

        SceneEditedEvent() = default;
        explicit SceneEditedEvent(const Scene* s) : scene(s) {}
    };

    /**
     * @brief Asks the scene editor to select a node and one element of its canvas, so the "UI elements" section shows it
     *
     * Answered like SelectSceneNodeRequestEvent (only for a node alive in the tree of the active scene, which becomes the selection and is revealed). The element is looked up in the canvas of
     * that node by pointer compare, never dereferenced before it is found: an element that is gone (a stale pointer of a finding after an edit) leaves the node selected alone.
     */
    struct SelectUIElementRequestEvent : public EventBase<SelectUIElementRequestEvent> {
        const Scene* scene = nullptr;
        const SceneNode* node = nullptr;
        const UIElement* element = nullptr;

        SelectUIElementRequestEvent() = default;
        SelectUIElementRequestEvent(const Scene* s, const SceneNode* n, const UIElement* e) : scene(s), node(n), element(e) {}
    };

    /**
     * @brief The canvas element selected in the "UI elements" section changed (another element, another node, none, a scene change)
     *
     * Sent by SceneEditorWidget once per change of the pair (node, element) or of the scene, never every frame; @c element is null when there is none. The pointers are for comparing and for
     * looking up, valid for the frame of the event only like those of SceneNodeSelectedEvent: the viewport finds the element again every frame (HierarchyModel::FindNode, ScenePick::FindElement)
     * and never dereferences what it kept. Emitted, not enqueued.
     */
    struct UIElementSelectedEvent : public EventBase<UIElementSelectedEvent> {
        const Scene* scene = nullptr;
        const SceneNode* node = nullptr;
        const UIElement* element = nullptr;

        UIElementSelectedEvent() = default;
        UIElementSelectedEvent(const Scene* s, const SceneNode* n, const UIElement* e) : scene(s), node(n), element(e) {}
    };

}  // namespace BECore
