#pragma once

#include <BECore/Types/Types.h>
#include <Events/EventBase.h>

namespace BECore {

    /**
     * @brief A chat window asks the Todo panel for a new entry about it: asks for the panel's New entry tab with a line naming the chat (it never opens the panel)
     *
     * Emitted, not enqueued, by `TerminalChatModel` (`terminal.fileTodo`, only while a Todo panel is registered) and answered by `TodoPanelModel`, with its panel open or closed. It carries the
     * chat's title and the launcher's label and nothing else: never the scrollback, the MCP client name or a token. Lives in the Todo folder because
     * the Terminal folder includes Todo's headers and the reverse would be a cycle.
     */
    struct TodoNewEntryRequestEvent : public EventBase<TodoNewEntryRequestEvent> {
        String tabTitle;
        String program;

        TodoNewEntryRequestEvent() = default;
        TodoNewEntryRequestEvent(String title, String programLabel) : tabTitle(std::move(title)), program(std::move(programLabel)) {}
    };

    /**
     * @brief The Entries tab asks for a new chat window and pastes the id of the selected entry into its program
     *
     * Emitted, not enqueued, by `TodoEntriesModel` (`todo.entries.startAgent`) and answered by `TerminalChatsWidget`, which opens the window itself. The chat
     * sends nothing to the program: the person presses Enter.
     */
    struct TodoStartAgentRequestEvent : public EventBase<TodoStartAgentRequestEvent> {
        String entryId;

        TodoStartAgentRequestEvent() = default;
        explicit TodoStartAgentRequestEvent(String id) : entryId(std::move(id)) {}
    };

}  // namespace BECore
