#pragma once

#include <BECore/Control/ControlService.h>
#include <BECore/Scene/SceneControl.h>

namespace BECore {

    class SceneEditHistory;

    /**
     * @brief Registers the control API method `scene_put`: makes a node of the active scene, or the whole scene, match a snapshot as `scene_snapshot`
     * answers it, as one step of @p history, which must outlive @p service
     *
     * Rules, shapes and codes: `.claude/rules/control-scene-api.md`. Without @p authoring it is never the authoring mode. Registering twice replaces
     * the handler.
     */
    void RegisterScenePutControl(ControlService& service, SceneProvider activeScene, SceneAuthoringProvider authoring, SceneEditHistory& history);

}  // namespace BECore
