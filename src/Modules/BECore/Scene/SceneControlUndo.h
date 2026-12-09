#pragma once

#include <BECore/Scene/SceneControl.h>
#include <BECore/Widgets/DocumentUndoControl.h>

namespace BECore {

    class SceneEditHistory;

    /**
     * @brief Registers the control API methods over the edit history of the active scene: `undo`, `redo` and `history`. It is the history the editor's
     * Ctrl+Z uses, so a step of a client is taken back as one of the inspector.
     *
     * It also tells @p history who an edit is made by (SceneEditHistory::SetAuthorSource): the name of the client of the call that runs, `client <id>`
     * when it never named itself, `editor` when no call runs. @p service must outlive any use of @p history, and so must @p history the handlers.
     *
     * The param `document` of the three methods names an open document instead of the scene: @p documents is what reaches it (empty: none is known).
     * Shapes and codes: `.claude/rules/control-scene-api.md`. Registering twice replaces the handlers.
     */
    void RegisterSceneUndoControl(ControlService& service, SceneProvider activeScene, SceneEditHistory& history, DocumentUndoSources documents = {});

}  // namespace BECore
