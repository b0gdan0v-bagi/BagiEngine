#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <Widgets/AgentChat/AgentChatRunner.h>
#include <Widgets/Terminal/PtyProcess.h>
#include <Widgets/Terminal/TerminalLaunchers.h>
#include <Widgets/Terminal/TerminalSession.h>
#include <cstddef>
#include <cstdint>
#include <expected>

namespace BECore {

    /// A tab's number: counted up from 1 and never reused, so an ImGui id built from it stays the tab's for the whole run
    using TerminalTabId = uint32_t;

    /// At most this many tabs: `McpServer::kMaxIssuedClients` is 16 and shared with the chat's and the setup line's tokens, and a token the server
    /// evicts would cut a live tab off without a word
    inline constexpr size_t kMaxTerminalTabs = 8;

    inline constexpr size_t kMaxTerminalTabTitleBytes = 64;

    /// What a tab shows, and nothing the program must not see: the token is in the session's environment only
    struct TerminalTabView {
        TerminalTabId id = 0;
        String title;
        TerminalLauncherKind kind = TerminalLauncherKind::Shell;
        TerminalSessionPhase phase = TerminalSessionPhase::NotStarted;
        int exitCode = 0;
        /// `Failed`: why the program did not start
        String message;
        /// The program started without `BAGI_MCP_URL` and `BAGI_MCP_TOKEN`, because the editor's MCP server was off
        bool mcpOff = false;
        /// The MCP client of the tab (`terminal-<n>`), empty when it has none; its token is revoked when the tab ends but the name stays
        String clientName;
    };

    /**
     * @brief The Terminal panel's sessions, one per tab, and the MCP client each one holds. No ImGui, main thread only.
     *
     * Every tab has an MCP client of its own, issued when it starts (a restart is a new one) and revoked, once, as soon as the tab closes, restarts,
     * its program did not start or its program ended, and at the destructor: a program that is gone has no use for a secret that stands.
     * The active tab is the one the panel draws; every tab is updated each frame, so an inactive one keeps draining its output and its end is seen.
     * The tab ids are a counter that is never reused.
     */
    class TerminalTabs {
    public:
        using EnvironmentSource = MoveOnlyFunction<Optional<AgentChatTerminalEnvironment>()>;
        using RevokeSink = MoveOnlyFunction<void(StringView)>;
        using ProgramFinder = MoveOnlyFunction<Optional<String>(StringView)>;

        TerminalTabs();
        ~TerminalTabs();
        TerminalTabs(const TerminalTabs&) = delete;
        TerminalTabs& operator=(const TerminalTabs&) = delete;

        /// Asks @p source for the MCP address and a token of a new client at each start; the default is the editor's `AgentChatRunner`
        void SetEnvironmentSource(EnvironmentSource source);
        /// Called with the name of a client whose token ends; the default is `AgentChatRunner::RevokeTerminalClient`
        void SetRevokeSink(RevokeSink sink);
        /// Looks a program up for the launchers list; the default is `FindProgram`
        void SetProgramFinder(ProgramFinder finder);
        /// Starts this program in every tab instead of the launcher's (a test); empty goes back to the launcher's
        void SetProgram(Vector<String> arguments);
        /// The folder a tab starts in instead of the project's (a test); empty goes back to the project's, else the user's home
        void SetWorkingDirectory(String directory);
        void SetKillGraceMs(uint32_t milliseconds);

        /// Whether each launcher can start now: the Shell always, an agent when the finder has its program
        [[nodiscard]] Vector<TerminalLauncherInfo> DescribeLaunchers();

        /// Starts a tab of @p kind and makes it the active one. The error is a sentence: at the cap, or the launcher's `whyNot`. A program that does
        /// not start is not an error here: the tab exists and says `Failed`
        std::expected<TerminalTabId, String> Add(TerminalLauncherKind kind);

        bool Select(TerminalTabId id);
        /// Hangs the program up and revokes the tab's token. The right neighbour becomes active, else the left, else none
        bool Close(TerminalTabId id);
        /// Hangs the program up, revokes the old token and starts the same launcher again with a new client; the title the person gave stays
        bool Restart(TerminalTabId id);
        /// Control characters are dropped and the text is cut at a character boundary; nothing left restores the program's name
        bool Rename(TerminalTabId id, StringView title);

        /// Asks to close a tab, as its close button or the command does. Nothing is destroyed here: a draw may still hold the tab's session, so the
        /// request is settled by the next `Update`, which closes a tab whose program has ended at once and puts one that still runs to `GetPendingClose`
        void RequestClose(TerminalTabId id);
        /// The tab whose program still runs and whose close waits for the person's answer
        [[nodiscard]] Optional<TerminalTabId> GetPendingClose() const {
            return _pendingClose;
        }

        /// Closes the tab that waits (the program is hung up); false with none waiting
        bool ConfirmClose();
        /// Drops the waiting close, the tab stays
        void CancelClose();

        /// The person started to rename a tab (a double click, the menu); the panel shows the field while this holds
        void BeginRename(TerminalTabId id);
        [[nodiscard]] Optional<TerminalTabId> GetRenaming() const {
            return _renaming;
        }

        void EndRename();

        /// What the "+" starts: the launcher chosen last from the list. Only the panel's own state; `terminal.json` keeps it between runs
        void SetLauncherChoice(TerminalLauncherKind kind) {
            _launcherChoice = kind;
        }

        [[nodiscard]] TerminalLauncherKind GetLauncherChoice() const {
            return _launcherChoice;
        }

        /// Updates every session, settles a close request and revokes the token of a tab that has ended
        void Update();

        [[nodiscard]] size_t GetCount() const {
            return _tabs.size();
        }

        [[nodiscard]] bool IsFull() const {
            return _tabs.size() >= kMaxTerminalTabs;
        }

        /// In the order of the strip
        [[nodiscard]] const TerminalTabView& GetView(size_t index) const;
        [[nodiscard]] const TerminalTabView* FindView(TerminalTabId id) const;
        [[nodiscard]] Optional<TerminalTabId> GetActive() const {
            return _active;
        }

        /// The tab's session, null for an id that is not a tab; valid until that tab closes
        [[nodiscard]] TerminalSession* GetSession(TerminalTabId id);
        [[nodiscard]] TerminalSession* GetActiveSession();

    private:
        struct Tab {
            TerminalTabView view;
            /// What `Rename` with no text goes back to
            String programTitle;
            bool renamed = false;
            bool tokenHeld = false;
            UniquePtr<TerminalSession> session;
        };

        [[nodiscard]] size_t IndexOf(TerminalTabId id) const;
        /// Starts the session of @p tab again (or the first time) and issues its client
        void Start(Tab& tab);
        void Revoke(Tab& tab);
        void SyncView(Tab& tab);
        [[nodiscard]] String WorkingDirectory() const;

        Vector<UniquePtr<Tab>> _tabs;
        Optional<TerminalTabId> _active;
        Optional<TerminalTabId> _closeRequest;
        Optional<TerminalTabId> _pendingClose;
        Optional<TerminalTabId> _renaming;
        TerminalLauncherKind _launcherChoice = TerminalLauncherKind::Shell;
        TerminalTabId _nextId = 1;
        EnvironmentSource _environmentSource;
        RevokeSink _revokeSink;
        ProgramFinder _programFinder;
        Vector<String> _program;
        String _workingDirectory;
        uint32_t _killGraceMs = kDefaultPtyKillGraceMs;
    };

}  // namespace BECore
