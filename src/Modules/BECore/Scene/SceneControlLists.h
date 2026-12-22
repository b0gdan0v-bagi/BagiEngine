#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Reflection/TextView.h>
#include <BECore/Scene/SceneControl.h>
#include <cstdint>

namespace BECore {

    class SceneEditHistory;

    /// The answer of `scene_list_insert` and `scene_list_remove`. `component` looks at the registry's type name, `node` at the path of the
    /// NamedSceneNode (SceneControlNode.h) the handler resolved, `path` at the request's text
    struct SceneListAnswer {
        BE_CLASS(SceneListAnswer)

        /// The position the element went in at or came out of
        BE_REFLECT_FIELD uint64_t at = 0;
        BE_REFLECT_FIELD TextView component;
        BE_REFLECT_FIELD uint64_t id = 0;
        BE_REFLECT_FIELD TextView node;
        BE_REFLECT_FIELD TextView path;
        /// The elements the list holds after the edit
        BE_REFLECT_FIELD uint64_t size = 0;
    };

    /**
     * @brief Registers the control API methods that change the number of elements of a list of a component: `scene_list_insert` and
     * `scene_list_remove`.
     *
     * Each change is a step of @p history, which must outlive the handlers, and is announced by SceneEvents::SceneStructureEditedEvent. Only an insert
     * of a `value` while @p authoring interns, the names its element brings. Shapes and codes: `.claude/rules/control-scene-api.md`. Registering twice
     * replaces the handlers.
     */
    void RegisterSceneListsControl(ControlService& service, SceneProvider activeScene, SceneEditHistory& history, SceneAuthoringProvider authoring = {});

}  // namespace BECore
