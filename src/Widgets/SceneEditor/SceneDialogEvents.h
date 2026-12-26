#pragma once

#include <Events/EventBase.h>

namespace BECore {

    class Scene;
    class SceneNode;

    /**
     * @brief Asks the Add Node dialog (`SceneDialogsModel`) to open under @c parent, the root of @c scene when null
     *
     * Sent by SceneEditorWidget for the hierarchy's "Add" menu items. Emitted, not enqueued. The pointers are valid for the frame of the event; the model keeps them
     * and finds the node in the tree of the active scene again every frame, closing the dialog when it is gone.
     */
    struct SceneAddNodeRequestEvent : public EventBase<SceneAddNodeRequestEvent> {
        Scene* scene = nullptr;
        SceneNode* parent = nullptr;

        SceneAddNodeRequestEvent() = default;
        SceneAddNodeRequestEvent(Scene* s, SceneNode* p) : scene(s), parent(p) {}
    };

    /**
     * @brief Asks the Add Component dialog to open for @c node; a null or a locked node opens nothing
     *
     * Sent by the inspector's Add Component button. Pointers as in SceneAddNodeRequestEvent.
     */
    struct SceneAddComponentRequestEvent : public EventBase<SceneAddComponentRequestEvent> {
        Scene* scene = nullptr;
        SceneNode* node = nullptr;

        SceneAddComponentRequestEvent() = default;
        SceneAddComponentRequestEvent(Scene* s, SceneNode* n) : scene(s), node(n) {}
    };

    /**
     * @brief Asks the New Node File dialog to open for @c node, with the reference made from its name in the field
     *
     * Sent by SceneEditorWidget for the hierarchy's "New Node File..." item and the row `sceneEditor.newNodeFile` with no argument. A node that is not in the tree of the
     * active scene opens nothing. Pointers as in SceneAddNodeRequestEvent.
     */
    struct SceneNewNodeFileRequestEvent : public EventBase<SceneNewNodeFileRequestEvent> {
        Scene* scene = nullptr;
        SceneNode* node = nullptr;

        SceneNewNodeFileRequestEvent() = default;
        SceneNewNodeFileRequestEvent(Scene* s, SceneNode* n) : scene(s), node(n) {}
    };

    /**
     * @brief The New Node File dialog replaced a node of @c scene by @c instance, an instance of the file it wrote
     *
     * SceneEditorWidget lets go of what it kept of the old node and selects and reveals @c instance. The pointers are valid for the frame of the event.
     */
    struct SceneNodeFileMadeEvent : public EventBase<SceneNodeFileMadeEvent> {
        Scene* scene = nullptr;
        SceneNode* instance = nullptr;

        SceneNodeFileMadeEvent() = default;
        SceneNodeFileMadeEvent(Scene* s, SceneNode* i) : scene(s), instance(i) {}
    };

    /**
     * @brief The Add Node dialog added the authored node @c node under @c parent (never null: the root when the request named none)
     *
     * SceneEditorWidget answers with the reveal and selection of @c node. The pointers are valid for the frame of the event.
     */
    struct SceneNodeAddedEvent : public EventBase<SceneNodeAddedEvent> {
        const Scene* scene = nullptr;
        SceneNode* parent = nullptr;
        const SceneNode* node = nullptr;

        SceneNodeAddedEvent() = default;
        SceneNodeAddedEvent(const Scene* s, SceneNode* p, const SceneNode* n) : scene(s), parent(p), node(n) {}
    };

}  // namespace BECore
