#pragma once

#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <Widgets/McpConnect/McpTerminalEnvironment.h>
#include <Widgets/Terminal/PtyProcess.h>
#include <Widgets/Terminal/TerminalLaunchers.h>
#include <Widgets/Terminal/TerminalSession.h>
#include <cstddef>
#include <cstdint>
#include <expected>

namespace BECore {

    struct EditorAgent;

    /// A chat's number: counted up from 1 and never reused, so an ImGui id built from it stays the chat's for the whole run
    using TerminalChatId = uint32_t;

    /// At most this many chats: `McpServer::kMaxIssuedClients` is 16 and shared with the tokens of the setup texts, and a token the server
    /// evicts would cut a live chat off without a word
    inline constexpr size_t kMaxTerminalChats = 8;

    inline constexpr size_t kMaxTerminalChatTitleBytes = 64;

    /// The text without its control characters (DEL included, so a stray escape cannot reach a window's title), cut within
    /// `kMaxTerminalChatTitleBytes` at a character boundary
    [[nodiscard]] String CleanTerminalChatTitle(StringView text);

    /**
     * @brief The folder a chat starts in, chosen from what is known without touching the disk.
     *
     * @p project when one is open. Else, unless the content comes from a package of the editor or a release package of an app (@p sealedPackage:
     * it takes no writes, and an agent writes where it starts), the outermost of @p contentRoots that holds the top one: the demo's root lies
     * inside the engine's checkout, so the agent sees the whole checkout and its docs, while a game repository is a root of its own. Else @p home.
     */
    [[nodiscard]] String ChooseTerminalChatFolder(const Path& project, const Vector<Path>& contentRoots, bool sealedPackage, StringView home);

    /**
     * @brief What a chat's agent is told: `NoProject` (`kEditorNoProjectAgentHint`) when no @p project is open, the content comes from a sealed package and the
     * editor offers no projects (@p offersProjects false: the demo's editor app), whatever the game says; else `Content` (the task is the open content,
     * `kEditorContentAgentHint`) when a project is open, the content is sealed, or the selected game says so (@p gameEditsContent, `IApp::AgentsEditContent`); else `Neutral`.
     *
     * The folder cannot decide it: the demo and a developer's chat both start in the engine's checkout. @p offersProjects is the `project.new` command, the one
     * that shows File > New app, so the hint never names a menu the editor lacks.
     */
    [[nodiscard]] TerminalAgentHint ChooseTerminalAgentHint(const Path& project, bool sealedPackage, bool gameEditsContent, bool offersProjects);

    /// What a chat shows, and nothing the program must not see: the token is in the session's environment only
    struct TerminalChatView {
        TerminalChatId id = 0;
        String title;
        TerminalLauncherKind kind = TerminalLauncherKind::Shell;
        /// `NotStarted` until `Begin`: a chat that has not begun has no program, no client and no token
        TerminalSessionPhase phase = TerminalSessionPhase::NotStarted;
        int exitCode = 0;
        /// `Failed`: why the program did not start. After a refused `Begin` (`Unavailable`) the sentence, until the next `Update`
        String message;
        /// The MCP client of the chat (`terminal-<n>`), empty before it began; its token is revoked when the program ends but the name stays
        String clientName;
        /// `McpConnectHost::GetGeneration()` of the server that issued the client; a different number now means that server is gone
        uint32_t serverGeneration = 0;
    };

    /// What `terminal.json` keeps of a chat
    struct TerminalRestoredChat {
        TerminalChatId id = 0;
        TerminalLauncherKind kind = TerminalLauncherKind::Shell;
        String title;
        /// In the file only: the editor that has the chat (`TerminalChatStore`)
        uint32_t slot = 1;
    };

    struct TerminalChatsSnapshot {
        Vector<TerminalRestoredChat> chats;
        /// The id the next chat would get: kept so an id of a closed chat is not reused by the next run either
        TerminalChatId nextChatId = 1;
    };

    CORE_ENUM(TerminalBeginResult, uint8_t, Started, NeedsMcp, Unavailable, NoSuchChat)

    /**
     * @brief The Terminal's chats, one session and one MCP client each, and the rule that a program never starts without the MCP server. No ImGui,
     * main thread only.
     *
     * `Add` makes a chat that has not begun and starts nothing. `Begin` starts the program with a client of its own when the server listens and
     * changes nothing otherwise (`NeedsMcp`), so a chat is never begun without the MCP and a running chat is never ended because the server is off.
     * The client's token is revoked, once, as soon as its chat closes, begins again, its program did not start or ended, and at the destructor: a
     * program that is gone has no use for a secret that stands. Every chat is updated each frame, so one nobody looks at keeps draining its output
     * and its end is seen. The ids are a counter that is never reused.
     *
     * A program may handle or ignore the hang-up and end only after the kill grace, so `Close` and `Begin` do not wait for the one they hang up:
     * `Update` reads its output away and drops it once it has ended.
     */
    class TerminalChats {
    public:
        using EnvironmentSource = MoveOnlyFunction<Optional<McpTerminalEnvironment>()>;
        using RevokeSink = MoveOnlyFunction<void(StringView)>;
        using ProgramFinder = MoveOnlyFunction<Optional<String>(StringView)>;
        using ServerStateSource = MoveOnlyFunction<McpServerState()>;

        TerminalChats();
        /// Hangs every program up before it waits for any, so it takes about one kill grace however many there are
        ~TerminalChats();
        TerminalChats(const TerminalChats&) = delete;
        TerminalChats& operator=(const TerminalChats&) = delete;

        /// Asks @p source for the MCP address and a token of a new client at each start; the default is `IssueMcpTerminalEnvironment`
        void SetEnvironmentSource(EnvironmentSource source);
        /// Called with the name of a client whose token ends; the default is `RevokeMcpTerminalClient`, which revokes only on the server that
        /// issued the client
        void SetRevokeSink(RevokeSink sink);
        /// Looks a program up for the launchers list and the start; the default is `FindTerminalProgram`
        void SetProgramFinder(ProgramFinder finder);
        /// Whether the server listens, and which one it is; the default is `GetMcpServerState`
        void SetServerState(ServerStateSource source);
        /// The person's file of the agent list (`EditorAgentCatalog`), read at each `Begin`; empty, the default, for the engine's list alone
        void SetAgentsFile(Path userFile);
        /// Starts this program in every chat instead of the launcher's (a test); empty goes back to the launcher's
        void SetProgram(Vector<String> arguments);
        /// The folder a chat starts in instead of the project's (a test); empty goes back to the project's, else the user's home
        void SetWorkingDirectory(String directory);
        void SetKillGraceMs(uint32_t milliseconds);

        /// Whether each launcher can start now: the Shell always, an agent when the finder has its program
        [[nodiscard]] Vector<TerminalLauncherInfo> DescribeLaunchers();

        /// The server as the source of `SetServerState` sees it now
        [[nodiscard]] McpServerState GetServerState();

        /// Makes a chat of @p kind that has not begun, titled `<Label> <n>` with n one above the highest of that kind in the list. The error is a
        /// sentence: at the cap, or the launcher's `whyNot`. No program starts and no client is issued
        std::expected<TerminalChatId, String> Add(TerminalLauncherKind kind);

        /// Puts the chats of the last run back, all not begun (a restored window starts no program unasked). A kind that is none, a zero or repeated
        /// id and whatever passes the cap are dropped; a title is cleaned and an empty one is made as `Add` does. The next id stays above every id
        /// seen and above @p nextChatId. A program that is missing now is not checked: `Begin` says it
        void Restore(Span<const TerminalRestoredChat> chats, TerminalChatId nextChatId);

        /// Starts the chat's program with a new client, or starts it again: the old program is hung up and its token revoked, but only after the new
        /// environment is in hand. `NeedsMcp` when the server does not listen (nothing changes, a running program keeps running), `Unavailable` when
        /// the agent list has no agent for the launcher or its program is missing (the sentence is the view's `message`), `Started` otherwise; a program that does not start is `Failed`
        /// in the view and its token is already revoked
        TerminalBeginResult Begin(TerminalChatId id);

        /// Hangs the program up and revokes the chat's token
        bool Close(TerminalChatId id);

        /// Asks to close a chat, as its close button does. Nothing is destroyed here: a draw may still hold the chat's session, so the request is
        /// settled by the next `Update`, which closes a chat whose program is not running at once and puts one that runs to `GetPendingClose`
        void RequestClose(TerminalChatId id);
        /// The chat whose program still runs and whose close waits for the person's answer
        [[nodiscard]] Optional<TerminalChatId> GetPendingClose() const {
            return _pendingClose;
        }

        /// Closes the chat that waits (the program is hung up); false with none waiting
        bool ConfirmClose();
        /// Drops the waiting close, the chat stays
        void CancelClose();

        /// Updates every session, settles a close request and revokes the token of a chat that has ended
        void Update();

        [[nodiscard]] size_t GetCount() const {
            return _chats.size();
        }

        [[nodiscard]] bool IsFull() const {
            return _chats.size() >= kMaxTerminalChats;
        }

        /// Moves with every add, close and restore: what a holder of the list persists on
        [[nodiscard]] uint32_t GetVersion() const {
            return _version;
        }

        /// In the order the chats were made
        [[nodiscard]] const TerminalChatView& GetView(size_t index) const;
        [[nodiscard]] const TerminalChatView* Find(TerminalChatId id) const;

        /// The chat's session, null for an id that is not a chat; valid until that chat closes
        [[nodiscard]] TerminalSession* GetSession(TerminalChatId id);

        [[nodiscard]] TerminalChatsSnapshot Snapshot() const;

        /// The programs of closed and restarted chats that have not ended yet (a test reads it)
        [[nodiscard]] size_t GetEndingCount() const {
            return _ending.size();
        }

    private:
        struct Chat {
            TerminalChatView view;
            /// The n of `<Label> <n>`, 0 for a title that is not of that form (a restored one the person's file changed)
            uint32_t titleNumber = 0;
            bool tokenHeld = false;
            UniquePtr<TerminalSession> session;
        };

        [[nodiscard]] Optional<String> LookUpProgram(StringView name);
        [[nodiscard]] size_t IndexOf(TerminalChatId id) const;
        [[nodiscard]] uint32_t NextTitleNumber(TerminalLauncherKind kind) const;
        [[nodiscard]] Chat& Emplace(TerminalChatId id, TerminalLauncherKind kind, String title);
        /// The line of @p agent, null for the Shell, on this platform, or the program of `SetProgram`
        [[nodiscard]] std::expected<TerminalStartLine, String> MakeStartLine(const EditorAgent* agent);
        /// Starts the session of @p chat with @p environment's variables. The caller has hung up a program the chat had before
        void Start(Chat& chat, TerminalStartLine line, McpTerminalEnvironment environment);
        void Revoke(Chat& chat);
        /// Hangs the program of @p chat up and keeps it in `_ending`
        void HangUp(Chat& chat);
        void DropEnded();
        void SyncView(Chat& chat);
        [[nodiscard]] String WorkingDirectory() const;

        Vector<UniquePtr<Chat>> _chats;
        Vector<UniquePtr<PtyProcess>> _ending;
        Optional<TerminalChatId> _closeRequest;
        Optional<TerminalChatId> _pendingClose;
        TerminalChatId _nextId = 1;
        uint32_t _version = 0;
        EnvironmentSource _environmentSource;
        RevokeSink _revokeSink;
        ProgramFinder _programFinder;
        ServerStateSource _serverState;
        Vector<String> _program;
        Path _agentsFile;
        String _workingDirectory;
        uint32_t _killGraceMs = kDefaultPtyKillGraceMs;
    };

}  // namespace BECore
