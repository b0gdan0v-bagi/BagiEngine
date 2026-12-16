#pragma once

#include <Events/EventBase.h>
#include <Widgets/Terminal/TerminalLaunchers.h>

namespace BECore {

    /**
     * @brief The "New chat" dialog's pick: a chat of this kind is wanted
     *
     * Emitted, not enqueued, by `TerminalNewChatModel` and answered by `TerminalChatsWidget`, which makes the chat and its window and remembers the kind as
     * the last choice.
     */
    struct TerminalChatRequestEvent : public EventBase<TerminalChatRequestEvent> {
        TerminalLauncherKind kind = TerminalLauncherKind::Shell;

        TerminalChatRequestEvent() = default;
        explicit TerminalChatRequestEvent(TerminalLauncherKind launcher) : kind(launcher) {}
    };

}  // namespace BECore
