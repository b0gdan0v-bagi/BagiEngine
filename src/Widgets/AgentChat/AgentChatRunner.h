#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/ChildProcess.h>
#include <BECore/Utils/Singleton.h>
#include <Widgets/AgentChat/AgentChatSettings.h>
#include <Widgets/AgentChat/AgentChatStream.h>
#include <cstdint>

namespace BECore {

    class AgentChatSession;
    class McpServer;

    /// The label of a turn's step in the edit history: `agent: ` and the first line of @p text that shows something, on one line, at most 100 bytes,
    /// as `group_label` of tools/agentchat/agentchat_backend.py; `agent turn` when there is nothing to show
    [[nodiscard]] String AgentChatGroupLabel(StringView text);

    /// What a test replaces; an empty member is the editor's own
    struct AgentChatRunnerSetup {
        AgentChatSession* session = nullptr;
        /// The folder the program starts in; empty: one of its own under the system temp folder
        String workingDirectory;
        /// Where the file that holds a turn's token is written; empty: the editor's user folder, or the working folder without one
        String configDirectory;
    };

    /// What a program the editor starts needs to reach its MCP server as a client of its own: a secret, so it goes into that program's
    /// environment and nowhere else
    struct AgentChatTerminalEnvironment {
        String url;
        String token;
        /// The MCP client the token belongs to (`terminal-<n>`), what `RevokeTerminalClient` takes; not a secret
        String clientName;
    };

    /**
     * @brief The chat's agent inside the editor: takes the place of the Python sidecar and answers each message by running the person's own
     * `claude` against the editor's MCP server (src/Widgets/AgentChat/CLAUDE.md, "The runner").
     *
     * It lives as long as the program, like the session: the panel is destroyed at a switch of the run mode, a turn is not. Main thread only.
     */
    class AgentChatRunner : public Singleton<AgentChatRunner> {
    public:
        explicit AgentChatRunner(AgentChatRunnerSetup setup = {});
        ~AgentChatRunner() override;

        /// The server the program's tools are served by, which must outlive the runner's use of it; null before it goes, which disconnects
        void SetServer(McpServer* server);

        /// Takes the sidecar's place in the session with @p settings; a message that waits is answered at the next Update()
        void Connect(AgentChatSettings settings);
        /// Gives the place back: a turn in work fails and its program is ended, which may take the kill grace of a program that does not listen
        void Disconnect();

        [[nodiscard]] bool IsConnected() const {
            return _connected;
        }

        /// Reads what the program wrote and takes what the session has to say. Costs a comparison while nothing happens; the program's output
        /// wakes the main loop
        void Update();

        /// The lines that connect the person's own `claude` to the editor's server, with a token issued to a new client (`agent-<n>`) by this call.
        /// They hold that token, so they are for the clipboard alone. None while there is no server or it does not listen
        [[nodiscard]] Optional<String> IssueSetup();

        /// The address of the server, a token issued to a new client (`terminal-<n>`) by this call and that client's name, for the environment of
        /// a tab of the Terminal panel (`BAGI_MCP_URL`, `BAGI_MCP_TOKEN`). None while there is no server or it does not listen
        [[nodiscard]] Optional<AgentChatTerminalEnvironment> IssueTerminalEnvironment();

        /// Ends the token of the client @p name that IssueTerminalEnvironment() named. False for a name of another prefix (the Terminal can never
        /// end the chat's or the setup line's token), for a client already revoked or gone, and without a server
        bool RevokeTerminalClient(StringView name);

    private:
        /// The program of the turn under way
        struct Run {
            Run(uint32_t turnId, StringView serverName) : turn(turnId), parser(serverName) {}

            uint32_t turn;
            UniquePtr<ChildProcess> process;
            AgentChatStreamParser parser;
            AgentChatUsage usage;
            String configFile;
            bool cancelled = false;
        };

        [[nodiscard]] AgentChatSession& Session() const;
        /// The program to run; none with @p problem saying what the person has to do
        [[nodiscard]] Optional<String> FindAgentProgram(String& problem) const;
        /// Tells the session what the runner can do now
        void PublishStatus();
        void TakeWork();
        void Start(uint32_t turn, const String& text);
        /// Writes the token file and starts the program of @p run; the message of why it could not
        [[nodiscard]] Optional<String> Launch(Run& run, const String& program, const String& text);
        void Cancel();
        /// Passes on what the program wrote and, once it ended, ends the turn
        void Follow();
        void Report(const AgentChatStreamEvent& event);
        void Finish(int exitCode);
        /// Kills the token, ends the program and forgets the run; the turn in the session is the caller's to end
        void EndRun();

        AgentChatRunnerSetup _setup;
        AgentChatSettings _settings;
        McpServer* _server = nullptr;
        UniquePtr<Run> _run;
        /// The program's conversation, to go on with; empty starts one
        String _conversation;
        Vector<String> _lines;                 // kept for their capacity
        Vector<AgentChatStreamEvent> _events;  // kept for their capacity
        Optional<uint64_t> _seenVersion;       // of the session, when its work was last taken
        bool _connected = false;
    };

}  // namespace BECore
