#pragma once

#include <BECore/Application/EditorRelaunch.h>
#include <BECore/Control/ControlClient.h>
#include <BECore/Control/ControlTypes.h>
#include <BECore/Mcp/McpProtocol.h>
#include <BECore/Mcp/McpTable.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/RefCounted/RefCounted.h>
#include <BECore/Threading/ConditionVariable.h>
#include <BECore/Threading/LockGuards.h>
#include <BECore/Threading/Mutex.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <RemoteControl/HttpServer.h>
#include <RemoteControl/McpJournal.h>
#include <chrono>
#include <cstdint>
#include <expected>

namespace BECore {

    class ControlService;

    struct McpServerSettings {
        /// Who may post: the holder of this bearer token, of a token issued to a client (McpServer::IssueClient()) and of the token of a turn
        /// (McpServer::BeginTurn()). Empty admits no holder of its own
        String token;

        /// How long a call waits for the editor before it is answered with a refusal; the call itself stays queued. The longest wait a tool asks for (`job_status`:
        /// kMaxJobWaitSeconds) is far below it and is parked in the service, so a waiting tool neither times out nor holds the calls behind it.
        std::chrono::milliseconds callTimeout{120'000};

        /// Where the calls are recorded (McpJournal); an empty folder keeps the file away, the Console lines stay
        McpJournalSettings journal;

        HttpServerSettings http{.logName = "MCP", .threadName = "MCP"};
    };

    /// Whether an issued client is one a relaunched editor admits too. What ends with the editor that made it, as one of its chats does, is not
    CORE_ENUM(McpClientLifetime, uint8_t, OutlivesEditor, EndsWithEditor)

    /**
     * @brief The editor's MCP server: `POST /mcp` on 127.0.0.1 (HttpServer), each message taken by HandleMcpMessage() over the control service.
     *
     * Its calls are those of the local client `mcp`, so the Activity panel and the edit history name it, and they run in the order they
     * arrive. A connection's thread waits for the main thread's answer, so the main loop has to run (a request wakes it) and Stop() has to
     * come before ControlService::Shutdown().
     *
     * A person can hand each agent a token of its own (IssueClient()): its calls are those of a client named `<prefix>-<n>`, and RevokeClient()
     * ends that token alone. The lasting token stays the client `mcp`.
     *
     * Every `tools/call` it serves is one line of the journal (McpJournal), written by the connection thread that served it.
     *
     * A turn at a time can run under a token of its own (BeginTurn(); no caller in the editor now), whose calls are another client's. A turn and an issued
     * client keep their changes in an edit group, so what they change is a step of the edit history authored by their name: the group is opened
     * before the first tool that writes, committed before one that splits the history (`undo`, a save) and opened again when `history` shows that
     * a Play or another scene took it away. A turn's group ends at EndTurn(). An issued client has no end of turn, and an open group makes the
     * control gate refuse `undo`, the saves and every other client's write, so its group is also committed after kGroupIdleCommit with no call
     * (CommitIdleGroups()), before a tool that writes of any other token, at RevokeClient(), when one issue more than kMaxIssuedClients evicts it and at Stop().
     */
    class McpServer {
    public:
        /// At most this many issued tokens stand at once; one more revokes the oldest
        static constexpr size_t kMaxIssuedClients = 16;

        /// An issued client that has made no call for this long has its group committed: a pause of the model, not of its work
        static constexpr std::chrono::seconds kGroupIdleCommit{10};

        /// A client made by IssueClient(): its name and the secret that reaches the server as that client
        struct IssuedClient {
            String name;
            String token;
        };

        McpServer(ControlService& service, IntrusivePtr<McpTable> table, McpServerSettings settings);
        ~McpServer();

        McpServer(const McpServer&) = delete;
        McpServer& operator=(const McpServer&) = delete;

        /// Starts listening on @p port (0 picks a free one) and returns the port in use. The error is a message for the log
        [[nodiscard]] std::expected<uint16_t, ControlError> Start(uint16_t port);

        /// Ends the waits of the calls under way and joins every thread, then commits the groups of the issued clients; a queued call still runs or
        /// is answered by the control service. Safe to call twice
        void Stop();

        [[nodiscard]] bool IsRunning() const {
            return _http.IsRunning();
        }

        /// 0 when the server is not running
        [[nodiscard]] uint16_t GetPort() const {
            return _http.GetPort();
        }

        [[nodiscard]] const McpTable& GetTable() const {
            return *_table;
        }

        /// The token of the person's own agent, McpServerSettings::token. A secret
        [[nodiscard]] const String& GetToken() const {
            return _token;
        }

        /**
         * @brief Admits a new token for a client named `<prefix>-<n>` (`n` counts from 1 per server and is never reused) until RevokeClient(), an eviction
         * by one issue more than kMaxIssuedClients or the end of the server. The token is a secret and lives in memory only. Any thread
         */
        [[nodiscard]] IssuedClient IssueClient(StringView prefix, McpClientLifetime lifetime = McpClientLifetime::OutlivesEditor);

        /// Ends the token of the client @p name; false when no such client stands. Any thread
        bool RevokeClient(StringView name);

        /// The names of the clients that hold a token, oldest first. Any thread
        [[nodiscard]] Vector<String> GetClientNames();

        /// The tokens a relaunched editor needs so that the same clients still reach it: the lasting one and those of the issued clients that
        /// outlive this editor. Revokes nothing, since the relaunch may fail. Secrets. Any thread
        [[nodiscard]] McpHandover ExportHandover();

        /// Admits the issued tokens of the server of an editor this one replaces, under their names, and goes on counting where it stopped. An
        /// entry that is no token of a McpServer is left out; the lasting token is McpServerSettings::token. Main thread, before the first client
        void RestoreClients(const McpHandover& handover);

        /// What each client that made a `tools/call` did in this run, the oldest last call first; no token is in it. The lasting token's client
        /// `mcp` and a turn's are listed like the rest. RevokeClient() drops the entry of its client. Any thread
        [[nodiscard]] Vector<McpClientStats> GetClientStats() {
            return _journal.GetClientStats();
        }

        /**
         * @brief Admits a new token, returned, until EndTurn() or the next BeginTurn(). Its calls are those of a new client named @p clientName,
         * and what they change is one step of the edit history named @p label (a label `edit_begin` takes). Main thread
         */
        [[nodiscard]] String BeginTurn(StringView clientName, String label);

        /// The token of the turn admits nothing from here on, and the open group of the turn is committed. Nothing without a turn. Main thread
        void EndTurn();

        /// Commits the group of each issued client whose last call was @p kGroupIdleCommit or more before @p now. A frame calls it; it allocates
        /// only when a commit is due. Main thread
        void CommitIdleGroups(std::chrono::steady_clock::time_point now);

    private:
        /// What a connection waits on. Counted, because a queued call answers after its wait has ended, and after the server is gone too
        struct Gate : RefCountedAtomic {
            Mutex mutex{BE_LOCK_SITE("MCP answers")};
            ConditionVariable changed;
            bool stopped = false;  // guarded by mutex
        };

        /// The edit group of one client: the turn's or an issued client's
        struct GroupState {
            IntrusivePtr<ControlClient> client;
            String label;
            /// An `edit_begin` was posted and no commit after it
            bool mayHaveGroup = false;
            /// When the last call of the client was posted, or reached the guard
            std::chrono::steady_clock::time_point lastPost;
        };

        struct IssuedEntry {
            String name;
            String token;
            McpClientLifetime lifetime = McpClientLifetime::OutlivesEditor;
            GroupState group;
        };

        /// The turn under way
        struct Turn {
            String token;
            String clientName;
            GroupState group;
        };

        /// The answer of one message; both fields are guarded by the gate's mutex
        struct Call : RefCountedAtomic {
            bool answered = false;
            Optional<String> response;
        };

        [[nodiscard]] HttpResponse Answer(const HttpRequest& request);

        /// The entry of an issued client @p name that holds @p token
        [[nodiscard]] IssuedEntry MakeIssuedEntry(String name, String token);

        /// Journals the call when the message was a `tools/call`; @p began is when its handling started
        void RecordCall(const Optional<McpToolCall>& call, StringView client, std::chrono::steady_clock::time_point began, const McpOutcome& outcome);

        /// The client the issued @p token belongs to; null for any other token. Every entry is compared, whichever matches. @p name, when given,
        /// gets the client's name (a ControlClient's own name belongs to the main thread)
        [[nodiscard]] IntrusivePtr<ControlClient> FindIssuedClient(StringView token, String* name = nullptr);

        /// The client of the turn @p token belongs to; null for any other token. @p name as for FindIssuedClient()
        [[nodiscard]] IntrusivePtr<ControlClient> FindTurnClient(StringView token, String* name = nullptr);

        /// The group of the turn or issued client @p token belongs to; null for the lasting token and any other. Under _groupsMutex, and only until it
        /// is released: the list of issued clients moves
        [[nodiscard]] GroupState* FindGroup(StringView token);

        /// The McpCallGuard of every call: opens or commits the group of a turn or an issued client around it, commits the groups of the issued
        /// clients that would refuse a call that writes, and posts it only while the token stands
        void PostGuarded(StringView token, const McpTool& tool, FunctionRef<void()> post);

        /// Whether the active scene has an open edit group, asked as @p client; false also when the editor does not say
        [[nodiscard]] bool AskGroupOpen(const IntrusivePtr<ControlClient>& client);

        /// Posts the edit_commit of @p group, when it may have one. Under _groupsMutex
        void CommitGroup(GroupState& group);

        /// Commits the group of every issued client but the one @p except holds. Under _groupsMutex
        void CommitIssuedGroups(const GroupState* except);

        /// Waits for @p call; false when the timeout passed or the server stops first
        bool Await(UniqueLock<Mutex>& lock, const Call& call);

        /// Ends the waits, those that begin later too
        void Wake();

        ControlService& _service;
        const IntrusivePtr<McpTable> _table;
        const String _token;
        const std::chrono::milliseconds _callTimeout;
        const IntrusivePtr<ControlClient> _client;
        IntrusivePtr<Gate> _gate;
        McpJournal _journal;
        /// One lock for the issued clients and the turn: a commit of one group and the write of another client are decided together. Never held
        /// across a wait for the main thread; held over a post, so whatever is queued under it is queued before a commit that follows
        Mutex _groupsMutex{BE_LOCK_SITE("MCP groups")};
        Vector<IssuedEntry> _issued;  // guarded by _groupsMutex, oldest first
        uint32_t _lastIssued = 0;     // guarded by _groupsMutex
        Optional<Turn> _turn;         // guarded by _groupsMutex
        /// Held by one call that writes or ends a group while its groups are settled and it is posted, so no other such call comes in between
        Mutex _groupOrder{BE_LOCK_SITE("MCP group order")};
        HttpServer _http;  // the last member: its threads call into the others
    };

    /// The HTTP answer for what the protocol said to one message: 200 with its JSON, 202 with no body for a message that gets none
    [[nodiscard]] HttpResponse MakeMcpHttpResponse(Optional<String> message);

    /**
     * @brief The token kept in @p file, or one that is written there for this user alone: @p fallback when it is a token, else a new one.
     *
     * It outlives the program, so the setup line a person gave their agent keeps working. An empty @p file, or one that cannot be written, gives a
     * token of this run only, with a warning. The token is never logged. @p fallback is the token of the editor this one replaces.
     */
    [[nodiscard]] String LoadOrCreateMcpToken(StringView file, StringView fallback = {});

    /// The three lines an agent's person pastes into a shell (POSIX syntax): the URL and the token as variables, then the `claude mcp add` that uses both
    [[nodiscard]] String MakeMcpSetupText(uint16_t port, StringView token);

}  // namespace BECore
