#pragma once

#include <Events/EventBase.h>

namespace BECore {

    /// PlaySession::Play() captured the scenes and the game has not started: whoever is to show the same again after the Stop notes it now
    struct ScenesCapturedEvent : public EventBase<ScenesCapturedEvent> {};

    /**
     * @brief Objects of the loaded scenes are going to be made anew: whoever keeps a pointer to a node, a component or an element of a scene drops it now
     *
     * Sent while every object is alive, by PlaySession::Stop() before anything of the Play is undone (the session still says Play, PlaySession::IsStopping()),
     * by PlaySession::RestartRun() (PlaySession::IsRestarting()) and, in any state of the session, by whatever replaces objects with no Stop, such as
     * NodeFileSync for a changed node file.
     */
    struct ScenesWillRestoreEvent : public EventBase<ScenesWillRestoreEvent> {};

    /**
     * @brief The new objects are in place. After a Stop the session says Edit and the scenes and the history of their edits are back as they were at Play.
     * Else the state of the session is what it was; after a changed node file the replaced nodes have their runtime ids and the history holds no step, and
     * after a restart of the run the scenes are as the game started on them
     */
    struct ScenesRestoredEvent : public EventBase<ScenesRestoredEvent> {};

}  // namespace BECore
