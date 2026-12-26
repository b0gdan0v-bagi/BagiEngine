#pragma once

#include <BECore/Types/Types.h>
#include <cstddef>

namespace BECore {

    class Scene;
    class SceneEditHistory;

    /**
     * @brief How many of the newest applied steps of the edit history were made by the control client @p client, none of anyone else among them
     *
     * The run starts at the history's position and goes down while a step's author is @p client, so a step of a person or of another client ends it, and so does
     * a kept step (EditStep::kept). A step is not always one author's: what a person edits while the client's group is open joins that step and is taken back with it. A chat's agent can make several
     * steps in one burst (the MCP server commits an idle client's group), and "revert what this chat did" means all of them. 0 when there is nothing to take back or it cannot be done now: no @p
     * scene, a history bound to another scene, an open group (the control gate refuses undo and its step does not exist yet), a remote program attached, or the newest applied step is not the client's
     * (a person's on top, or the client's own step already undone). Reads the steps by reference, no allocation.
     */
    [[nodiscard]] size_t FindRevertableSteps(const SceneEditHistory& history, Scene* scene, StringView client);

    /// Moves the history @p count steps down from its position; they stay in redo. False when nothing moved (@p count 0, or the history refused)
    bool RevertClientSteps(SceneEditHistory& history, Scene& scene, size_t count);

}  // namespace BECore
