#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Reflection/TextView.h>
#include <BECore/Scene/SceneControl.h>
#include <cstdint>

namespace BECore {

    class SceneEditHistory;

    /// The answer of `scene_remove_component`. `component` looks at the registry's type name, `node` at the path of the NamedSceneNode (SceneControlNode.h)
    /// the handler resolved
    struct SceneComponentAnswer {
        BE_CLASS(SceneComponentAnswer)

        BE_REFLECT_FIELD TextView component;
        BE_REFLECT_FIELD uint64_t id = 0;
        BE_REFLECT_FIELD TextView node;
    };

    /// The answer of `scene_add_component` and `scene_move_component`: as SceneComponentAnswer, with the place of the component among those of its type
    struct SceneComponentPlaceAnswer {
        BE_CLASS(SceneComponentPlaceAnswer)

        BE_REFLECT_FIELD TextView component;
        BE_REFLECT_FIELD uint64_t id = 0;
        BE_REFLECT_FIELD uint32_t index = 0;
        BE_REFLECT_FIELD TextView node;
    };

    /**
     * @brief Registers the control API methods that give a node of a scene a component, take one away and reorder those of one type:
     * `scene_add_component`, `scene_remove_component` and `scene_move_component`.
     *
     * Each change is a step of @p history, which must outlive the handlers, and is announced by SceneEvents::SceneStructureEditedEvent. Shapes and
     * codes: `.claude/rules/control-scene-api.md`. Registering twice replaces the handlers.
     */
    void RegisterSceneComponentsControl(ControlService& service, SceneProvider activeScene, SceneEditHistory& history);

}  // namespace BECore
