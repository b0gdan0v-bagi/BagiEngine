#pragma once

#include <BECore/Types/Types.h>
#include <Events/EventBase.h>

namespace BECore {

    /**
     * @brief A Terminal tab asks the Todo panel for a new entry about it: opens the panel on its New entry tab with a line naming the tab
     *
     * Emitted, not enqueued, by `TerminalPanelModel` (`terminal.fileTodo`) and answered by `TodoPanelModel`, with its panel open or closed. It carries the
     * tab's title and the launcher's label and nothing else: never the scrollback, the MCP client name or a token. Lives in the Todo folder because
     * the Terminal folder includes Todo's headers and the reverse would be a cycle.
     */
    struct TodoNewEntryRequestEvent : public EventBase<TodoNewEntryRequestEvent> {
        String tabTitle;
        String program;

        TodoNewEntryRequestEvent() = default;
        TodoNewEntryRequestEvent(String title, String programLabel) : tabTitle(std::move(title)), program(std::move(programLabel)) {}
    };

    /**
     * @brief The Entries tab asks the Terminal for a new tab with the id of the selected entry in its compose field
     *
     * Emitted, not enqueued, by `TodoEntriesModel` (`todo.entries.startAgent`) and answered by `TerminalPanelModel`, with its panel open or closed. The
     * Terminal sends nothing to the program: the person presses Enter.
     */
    struct TodoStartAgentRequestEvent : public EventBase<TodoStartAgentRequestEvent> {
        String entryId;

        TodoStartAgentRequestEvent() = default;
        explicit TodoStartAgentRequestEvent(String id) : entryId(std::move(id)) {}
    };

}  // namespace BECore
