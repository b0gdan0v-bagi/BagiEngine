#pragma once

#include <BECore/Scene/SceneControl.h>

namespace BECore {

    class FileSystem;
    class SceneEditHistory;

    /**
     * @brief Registers the control API method `scene_import_layout`, which makes the nodes of a layout file (ReadGlbLayout) in the active scene
     *
     * The file and the models its nodes name are looked up in @p files, and the call is one step of @p history; both must outlive the handler.
     * Without @p authoring a node takes only a name the PoolString pool holds. Shapes and codes: `.claude/rules/control-scene-api.md`.
     * Registering twice replaces the handler.
     */
    void RegisterSceneImportControl(ControlService& service, SceneProvider activeScene, SceneAuthoringProvider authoring, SceneEditHistory& history, const FileSystem& files);

}  // namespace BECore
