#pragma once

#include <BECore/Scene/SceneControl.h>

namespace BECore {

    /**
     * @brief Registers `scene_find` (`{name?, component?, field?, value?, limit?}`): the nodes of the active scene that meet every criterion given,
     * listed as `scene_tree` lists them. A read, also of the generated nodes. Shapes and codes: `.claude/rules/control-scene-api.md`.
     * Registering twice replaces the handler.
     */
    void RegisterSceneFindControl(ControlService& service, SceneProvider activeScene);

}  // namespace BECore
