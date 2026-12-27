#pragma once

namespace BECore {

    class Scene;

    /// The active scene of the program's SceneManager, null without one
    [[nodiscard]] Scene* FindActiveScene();

    /**
     * @brief The scene a drag that began in @p dragScene gives its start values back to: @p activeScene when it is that one, else the one of the program's SceneManager at that address, as
     * after a switch of the active scene. Null when no such scene is loaded. @p dragScene is only compared, so it may be gone
     */
    [[nodiscard]] Scene* FindDragScene(Scene* activeScene, const Scene* dragScene);

}  // namespace BECore
