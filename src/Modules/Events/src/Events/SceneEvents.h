#pragma once

#include <BECore/Math/Vec3.h>
#include <BECore/Scene/SceneView.h>
#include <Events/EventBase.h>

namespace BECore {
    class IComponent;
    class Scene;
    class SceneNode;
}  // namespace BECore

namespace BECore::SceneEvents {

    /// Once per frame. deltaTime is the frame time in seconds (Time::GetDeltaTime()), zero when the clock has not advanced.
    struct SceneUpdateEvent : public EventBase<SceneUpdateEvent> {
        BE_EVENT(SceneUpdateEvent)
        BE_REFLECT_FIELD float deltaTime = 0.0f;

        SceneUpdateEvent() = default;
        explicit SceneUpdateEvent(float dt) : deltaTime(dt) {}
    };

    /// Zero or more times per frame, before SceneUpdateEvent. deltaTime is the fixed step (Time::GetFixedDeltaTime()), always the same value.
    struct SceneFixedUpdateEvent : public EventBase<SceneFixedUpdateEvent> {
        BE_EVENT(SceneFixedUpdateEvent)
        BE_REFLECT_FIELD float deltaTime = 0.0f;

        SceneFixedUpdateEvent() = default;
        explicit SceneFixedUpdateEvent(float dt) : deltaTime(dt) {}
    };

    /**
     * @brief Once per fixed step, after SceneFixedUpdateEvent and everything it ran: for what advances the state those handlers set up, such as a
     * simulation of the whole scene. deltaTime is the fixed step.
     */
    struct SceneSimulationEvent : public EventBase<SceneSimulationEvent> {
        BE_EVENT(SceneSimulationEvent)
        BE_REFLECT_FIELD float deltaTime = 0.0f;

        SceneSimulationEvent() = default;
        explicit SceneSimulationEvent(float dt) : deltaTime(dt) {}
    };

    /**
     * @brief The scene's active view (Scene::GetActiveView()) changed since this event was last sent.
     *
     * Emitted from Scene::Update() (never from Draw()), once per change however many frames the view changed in, so a handler may change the
     * scene. `view` is the view in effect at that moment. Global like the other scene events: filter on `scene` or use SubscribeInScene.
     */
    struct SceneViewChangedEvent : public EventBase<SceneViewChangedEvent> {
        const Scene* scene = nullptr;
        ActiveSceneView view;

        SceneViewChangedEvent() = default;
        SceneViewChangedEvent(const Scene* s, const ActiveSceneView& v) : scene(s), view(v) {}
    };

    /**
     * @brief The origin of `scene` moved: every scene position lost `offset` (`BECore/Scene/Origin/CLAUDE.md`)
     *
     * Sent from Scene::Update() once the transforms, the components and the systems have moved, so a handler moves only what it keeps itself.
     */
    struct SceneOriginShiftedEvent : public EventBase<SceneOriginShiftedEvent> {
        BE_EVENT(SceneOriginShiftedEvent)
        BE_REFLECT_FIELD Vec3 offset;
        const Scene* scene = nullptr;

        SceneOriginShiftedEvent() = default;
        SceneOriginShiftedEvent(const Scene* s, const Vec3& o) : offset(o), scene(s) {}
    };

    /**
     * @brief A client of the control API wrote a field of a component of `node` of `scene` (`scene_set`), or its layer (`scene_set_node`), which no
     * step of the scene edit history records: `node` is generated or below a generated one.
     *
     * Sent after the write, for who keeps track of unsaved changes. Both are alive when it is sent.
     */
    struct SceneNodeEditedEvent : public EventBase<SceneNodeEditedEvent> {
        const Scene* scene = nullptr;
        const SceneNode* node = nullptr;

        SceneNodeEditedEvent() = default;
        SceneNodeEditedEvent(const Scene* s, const SceneNode* n) : scene(s), node(n) {}
    };

    /**
     * @brief A client of the control API changed what `scene` is made of (its nodes, their names, components or list elements), or put a snapshot or
     * a layout into it (`scene_put` and `scene_import_layout`, which may write values alone), through the scene edit history.
     *
     * Sent synchronously right after the change, before anything else is made: a node or a component a subscriber points at may be gone, and its address
     * not yet given to another. The unsaved mark is the history's, so an undo clears it.
     */
    struct SceneStructureEditedEvent : public EventBase<SceneStructureEditedEvent> {
        const Scene* scene = nullptr;

        SceneStructureEditedEvent() = default;
        explicit SceneStructureEditedEvent(const Scene* s) : scene(s) {}
    };

    /**
     * @brief SceneEditHistory::RemoveNode() is about to take `node` of `scene`, with everything below it, out of the tree, keeping for the undo what they
     * hold at that moment.
     *
     * Sent synchronously while the node is still in the tree, so that who holds values in it that are not an edit yet (a drag in progress) gives them
     * back first. A handler changes no structure and makes no step.
     */
    struct SceneNodeRemovingEvent : public EventBase<SceneNodeRemovingEvent> {
        const Scene* scene = nullptr;
        const SceneNode* node = nullptr;

        SceneNodeRemovingEvent() = default;
        SceneNodeRemovingEvent(const Scene* s, const SceneNode* n) : scene(s), node(n) {}
    };

    /**
     * @brief SceneEditHistory is about to take `component` off `node` of `scene` (RemoveComponent(), or AddComponent() replacing it), keeping for the undo
     * what it holds at that moment.
     *
     * The contract of SceneNodeRemovingEvent, with the component still on its node.
     */
    struct SceneComponentRemovingEvent : public EventBase<SceneComponentRemovingEvent> {
        const Scene* scene = nullptr;
        const SceneNode* node = nullptr;
        const IComponent* component = nullptr;

        SceneComponentRemovingEvent() = default;
        SceneComponentRemovingEvent(const Scene* s, const SceneNode* n, const IComponent* c) : scene(s), node(n), component(c) {}
    };

    /// A client of the control API saved `scene` into SceneConfig (`scene_save`, `doc_save`). Sent after the file is written, for who keeps track of unsaved changes
    struct SceneSavedEvent : public EventBase<SceneSavedEvent> {
        const Scene* scene = nullptr;

        SceneSavedEvent() = default;
        explicit SceneSavedEvent(const Scene* s) : scene(s) {}
    };

}  // namespace BECore::SceneEvents
