#pragma once

#include <Events/EventBase.h>
#include <Widgets/Terminal/TerminalLaunchers.h>

namespace BECore {

    /**
     * @brief The "New chat" dialog's pick: a chat of this key is wanted
     *
     * Emitted, not enqueued, by `TerminalNewChatModel` and answered by `TerminalChatsWidget`, which makes the chat and its window and remembers the kind as
     * the last choice.
     */
    struct TerminalChatRequestEvent : public EventBase<TerminalChatRequestEvent> {
        PoolString kind = EditorAgentKeys::shell;

        TerminalChatRequestEvent() = default;
        explicit TerminalChatRequestEvent(PoolString launcher) : kind(launcher) {}
    };

}  // namespace BECore
