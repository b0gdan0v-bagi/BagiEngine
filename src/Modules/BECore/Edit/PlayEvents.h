#pragma once

#include <Events/EventBase.h>

namespace BECore {

    /// PlaySession::Play() captured the scenes and the game has not started: whoever is to show the same again after the Stop notes it now
    struct ScenesCapturedEvent : public EventBase<ScenesCapturedEvent> {};

    /**
     * @brief PlaySession::Stop() is going to restore the scenes: whoever keeps a pointer to a node, a component or an element of a scene drops it now
     *
     * Sent before anything of the Play is undone: the session still says Play and every object is alive.
     */
    struct ScenesWillRestoreEvent : public EventBase<ScenesWillRestoreEvent> {};

    /// The Stop is done: the scenes and the history of their edits are back as they were at Play, and the session says Edit
    struct ScenesRestoredEvent : public EventBase<ScenesRestoredEvent> {};

}  // namespace BECore
