#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Reflection/TextView.h>
#include <BECore/Scene/SceneControl.h>
#include <cstdint>

namespace BECore {

    /// The answer of `scene_set_node`. `node` looks at the path of the NamedSceneNode (SceneControlNode.h) the handler resolved
    struct SceneSetNodeAnswer {
        BE_CLASS(SceneSetNodeAnswer)

        BE_REFLECT_FIELD uint64_t id = 0;
        BE_REFLECT_FIELD int32_t layer = 0;
        BE_REFLECT_FIELD TextView node;
    };

    /**
     * @brief Registers the control API method that writes what a node of a scene holds itself: `scene_set_node`, its draw layer.
     *
     * A node's name is written by `scene_rename_node` (SceneControlStructure.h). The layer of an authored node is a step of @p history,
     * `CoreManager::GetSceneEditHistory()` when it is null (asked at each call).
     * Shapes and codes: `.claude/rules/control-scene-api.md`. Registering twice replaces the handler.
     */
    void RegisterSceneNodeControl(ControlService& service, SceneProvider activeScene, SceneEditHistory* history = nullptr);

}  // namespace BECore
