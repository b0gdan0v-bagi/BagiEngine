#pragma once

#include <Events/EventBase.h>

namespace BECore {

    /// PlaySession::Play() captured the scenes and the game has not started: whoever is to show the same again after the Stop notes it now
    struct ScenesCapturedEvent : public EventBase<ScenesCapturedEvent> {};

    /**
     * @brief Objects of the loaded scenes are going to be made anew: whoever keeps a pointer to a node, a component or an element of a scene drops it now
     *
     * Sent while every object is alive, by PlaySession::Stop() before anything of the Play is undone (the session still says Play) and by NodeFileSync before
     * it replaces instances of a changed node file.
     */
    struct ScenesWillRestoreEvent : public EventBase<ScenesWillRestoreEvent> {};

    /**
     * @brief The new objects are in place and the session says Edit. After a Stop the scenes and the history of their edits are back as they were at Play;
     * after a changed node file the replaced nodes have their runtime ids and the history holds no step
     */
    struct ScenesRestoredEvent : public EventBase<ScenesRestoredEvent> {};

}  // namespace BECore
