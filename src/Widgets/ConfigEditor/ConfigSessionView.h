#pragma once

#include <BECore/Edit/EditGesture.h>
#include <Widgets/ConfigEditor/ConfigTreeDrawer.h>
#include <Widgets/ConfigEditor/ReflectedConfigDrawer.h>
#include <cstdint>

namespace BECore {

    class ConfigDocumentSession;

    /**
     * @brief One view of a config session in ImGui: its objects or its XML tree, and what a view keeps between two frames
     *
     * The slot of the Config Editor and the window of a config asset each have one, and several may draw one session. A view keeps no pointer to it:
     * what it made of the session (labels, the text of the fields) is made again when the open count or the version of the history moved by anything
     * but its own `Draw`, which covers another view, an undo, a client and another session.
     */
    class ConfigSessionView {
    public:
        /// Draws @p session in the current ImGui window and takes the edits into it; one gesture of the person is one step. At most once a frame
        void Draw(ConfigDocumentSession& session);

    private:
        /// Makes what the drawers keep fit @p session
        void Sync(ConfigDocumentSession& session);

        ConfigTreeDrawer _tree;
        ReflectedConfigDrawer _objects;
        EditGesture _gesture;
        uint64_t _version = 0;    // of the history, as of the end of the last `Draw`
        uint32_t _openCount = 0;  // of the session, the same; 0: nothing was drawn
        int _frame = 0;           // the ImGui frame of the last `Draw`
    };

}  // namespace BECore
