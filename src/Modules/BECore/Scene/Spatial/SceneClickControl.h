#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Scene/SceneControl.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    /// The answer of `scene_click`
    struct SceneClickAnswer {
        BE_CLASS(SceneClickAnswer)

        BE_REFLECT_FIELD bool consumed = false;
        BE_REFLECT_FIELD uint64_t id = 0;
        BE_REFLECT_FIELD String node;
        BE_REFLECT_FIELD double outputX = 0.0;
        BE_REFLECT_FIELD double outputY = 0.0;
        BE_REFLECT_FIELD PoolString takenBy;
    };

    /**
     * @brief Registers the control API method that clicks a 3D node by name: `scene_click`, at a point where one of its meshes or models is the nearest,
     * through `UIInput` as `click_at` does.
     *
     * Which renderers and points count, shapes and codes: `.claude/rules/control-scene-api.md`. Registering twice replaces the handler.
     */
    void RegisterSceneClickControl(ControlService& service, SceneProvider activeScene);

}  // namespace BECore
