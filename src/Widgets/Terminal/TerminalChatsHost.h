#pragma once

#include <BECore/File/Path.h>
#include <BECore/Utils/Singleton.h>
#include <Events/RenderEvents.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/EditorLayout/UserFile.h>
#include <Widgets/Terminal/TerminalChats.h>
#include <Widgets/Terminal/TerminalSettings.h>

namespace BECore {

    /**
     * @brief What of the editor's chats outlives the widget that shows them: the list `TerminalChats`, the remembered launcher and `terminal.json`
     *
     * A Singleton, so a switch of the run mode destroys the windows and no chat. Its end is the chats' end: every program is hung up and every token
     * revoked (`Application::Cleanup`). While no widget shows the chats it updates them at every `RenderEvents::NewFrameEvent`: a program nobody drains
     * blocks, and a terminal query gets no answer. Another running editor's chats in the file are never brought back or dropped
     * (`TerminalChatStore`). Main thread only.
     */
    class TerminalChatsHost : public Singleton<TerminalChatsHost>, public SubscriptionHolder {
    public:
        TerminalChatsHost();
        /// One last write of what a refused one left
        ~TerminalChatsHost() override;

        /// Reads @p settingsFile and puts its chats back, not begun; an empty path reads and writes none. Only the first call does anything, so a widget
        /// made again keeps the chats as they are
        void Open(Path settingsFile, UserFileRetry::Clock::time_point now = UserFileRetry::Clock::now());

        [[nodiscard]] TerminalChats& GetChats() {
            return _chats;
        }

        /// The launcher the person picked last
        [[nodiscard]] TerminalLauncherKind GetLauncher() const {
            return _launcher;
        }

        /// Written with the list by the next `Persist`
        void SetLauncher(TerminalLauncherKind kind) {
            _launcher = kind;
            _pickedLauncher = kind;
        }

        /// Writes the list and the last choice. A refused write, or a file `Open` could not read, is tried again by `Update` until it succeeds
        /// (`UserFileRetry`). @p lockWaitMs: how long another editor's hold of the file is waited out (`EditorFileLock`)
        void Persist(UserFileRetry::Clock::time_point now = UserFileRetry::Clock::now(), uint32_t lockWaitMs = kEditorFileLockWaitMs);

        /// Updates the chats and writes the file when the list changed or the next try is due
        void Update(UserFileRetry::Clock::time_point now = UserFileRetry::Clock::now());

        /// While shown, the widget calls `Update` itself, so that a closed chat's window is gone before anything is drawn
        void SetShown(bool shown) {
            _shown = shown;
        }

    private:
        void OnNewFrame(const RenderEvents::NewFrameEvent& event);

        bool _opened = false;
        bool _shown = false;
        /// Before `_chats`: its slots are given up after the programs are hung up
        TerminalChatStore _store;
        TerminalLauncherKind _launcher = TerminalLauncherKind::Shell;
        /// Chosen since the last write
        Optional<TerminalLauncherKind> _pickedLauncher;
        uint32_t _savedVersion = 0;
        UserFileRetry _retry;
        TerminalChats _chats;
    };

}  // namespace BECore
