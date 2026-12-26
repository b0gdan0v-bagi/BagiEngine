#pragma once

#include <BECore/Memory/ArenaAllocator.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Scene/SceneControl.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    class SceneEditHistory;

    /// The answer of the methods that edit the node tree
    struct SceneStructureNodeAnswer {
        BE_CLASS(SceneStructureNodeAnswer)

        BE_REFLECT_FIELD uint64_t id = 0;
        /// The path of the node after the change; of a removed node, the one it was named by
        BE_REFLECT_FIELD ArenaString node;
    };

    /// The answer of `scene_duplicate_node`: the first copy, and with `count` every copy in their order
    struct SceneStructureCopyAnswer {
        BE_CLASS(SceneStructureCopyAnswer)

        BE_REFLECT_FIELD uint64_t id = 0;
        BE_REFLECT_FIELD ArenaString node;
        BE_REFLECT_FIELD Optional<ArenaVector<SceneStructureNodeAnswer>> copies;
    };

    /**
     * @brief Registers the control API methods that edit the node tree of a scene: `scene_add_node`, `scene_remove_node`, `scene_move_node`,
     * `scene_rename_node` and `scene_duplicate_node` (the answer of the last is the copy, as `scene_add_node`'s is the new node).
     *
     * Each change is a step of @p history, which must outlive the handlers, and is announced by SceneEvents::SceneStructureEditedEvent. Without
     * @p authoring a node takes only a name the PoolString pool holds. Shapes and codes: `.claude/rules/control-scene-api.md`. Registering twice
     * replaces the handlers.
     */
    void RegisterSceneStructureControl(ControlService& service, SceneProvider activeScene, SceneAuthoringProvider authoring, SceneEditHistory& history);

}  // namespace BECore
