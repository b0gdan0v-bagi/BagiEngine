#include "AgentChatRunner.h"

#include <BECore/File/File.h>
#include <BECore/File/Path.h>
#include <BECore/Mcp/McpTable.h>
#include <BECore/Text/Utf8.h>
#include <BECore/Time/FrameWake.h>
#include <Widgets/AgentChat/AgentChatClaude.h>
#include <Widgets/AgentChat/AgentChatSession.h>
#include <Widgets/EditorLayout/EditorSettings.h>
#if BE_WITH_REMOTE_CONTROL
#include <RemoteControl/McpServer.h>
#endif
#include <filesystem>
#include <random>

namespace BECore {

    namespace {

        constexpr StringView kBackendName = "claude";
        /// Fixed, so the program finds its conversations of a folder again, and holding no file of a project that would join a run
        constexpr StringView kWorkFolderName = "bagi-agentchat";
        constexpr StringView kNoServerError = "the MCP server of the editor is not running: press Disconnect, then Start the agent";

        /// The client of a setup is named `agent-<n>`, which the Console's text filter and the journal show
        constexpr StringView kSetupClientPrefix = "agent";
        constexpr StringView kTerminalClientPrefix = "terminal";

        constexpr StringView kLabelPrefix = "agent: ";
        constexpr StringView kEmptyLabel = "agent turn";
        constexpr size_t kMaxLabelBytes = 100;  // under what `edit_begin` takes, so the label is never refused for its length
        constexpr StringView kEllipsis = "\xE2\x80\xA6";

        bool IsLineBreak(char32_t codePoint) {
            return codePoint == U'\n' || codePoint == U'\r' || codePoint == 0x2028 || codePoint == 0x2029;
        }

        bool IsSpaceCharacter(char32_t codePoint) {
            return codePoint == U' ' || (codePoint >= U'\t' && codePoint <= U'\r') || codePoint == 0x85 || codePoint == 0xA0 || codePoint == 0x1680 || (codePoint >= 0x2000 && codePoint <= 0x200A) ||
                   codePoint == 0x2028 || codePoint == 0x2029 || codePoint == 0x202F || codePoint == 0x205F || codePoint == 0x3000;
        }

        /// A character that shows nothing: a control, a format mark (zero width, direction) or a code point of private use
        bool IsInvisible(char32_t codePoint) {
            return codePoint < U' ' || (codePoint >= 0x7F && codePoint <= 0x9F) || codePoint == 0xAD || (codePoint >= 0x200B && codePoint <= 0x200F) || (codePoint >= 0x202A && codePoint <= 0x202E) ||
                   (codePoint >= 0x2060 && codePoint <= 0x206F) || (codePoint >= 0xE000 && codePoint <= 0xF8FF) || codePoint == 0xFEFF || (codePoint >= 0xFFF9 && codePoint <= 0xFFFB) ||
                   codePoint >= 0xE0000;
        }

#if BE_WITH_REMOTE_CONTROL
        /// The folder of the program under the system temp folder; empty without one
        String NeutralFolder() {
            std::error_code error;
            const std::filesystem::path temp = std::filesystem::temp_directory_path(error);  //-NoStd: the system temp folder, which the file layer has no call for
            if (error) {
                return {};
            }
            const auto utf8 = temp.u8string();
            const Path folder = Path(StringView(reinterpret_cast<const char*>(utf8.data()), utf8.size())) / kWorkFolderName;
            return String(folder.View().data(), folder.View().size());
        }
#endif

    }  // namespace

    String AgentChatGroupLabel(StringView text) {
        String label(kLabelPrefix.data(), kLabelPrefix.size());
        String words;
        bool space = false;
        size_t pos = 0;
        while (pos < text.size()) {
            const char32_t codePoint = Utf8::DecodeNext(text, pos);
            if (IsLineBreak(codePoint) && !words.empty()) {
                break;
            }
            if (IsSpaceCharacter(codePoint)) {
                space = !words.empty();
                continue;
            }
            if (IsInvisible(codePoint)) {
                continue;
            }
            if (space) {
                words.push_back(' ');
                space = false;
            }
            Utf8::Append(words, codePoint);
            // Enough to know that the line is cut; a message may be long
            if (words.size() > kMaxLabelBytes) {
                break;
            }
        }
        if (words.empty()) {
            return String(kEmptyLabel.data(), kEmptyLabel.size());
        }
        if (label.size() + words.size() > kMaxLabelBytes) {
            size_t end = kMaxLabelBytes - label.size() - kEllipsis.size();
            // Back to the start of the character the cut fell into
            while (end > 0 && (static_cast<uint8_t>(words[end]) & 0xC0) == 0x80) {
                --end;
            }
            while (end > 0 && words[end - 1] == ' ') {
                --end;
            }
            words.resize(end);
            words.append(kEllipsis.data(), kEllipsis.size());
        }
        label.append(words);
        return label;
    }

    AgentChatRunner::AgentChatRunner(AgentChatRunnerSetup setup) : _setup(std::move(setup)) {}

    AgentChatRunner::~AgentChatRunner() {
        Disconnect();
    }

    AgentChatSession& AgentChatRunner::Session() const {
        return _setup.session != nullptr ? *_setup.session : AgentChatSession::GetInstance();
    }

    void AgentChatRunner::SetServer(McpServer* server) {
        if (server == _server) {
            return;
        }
        if (_server != nullptr) {
            // The turn's token and group are the old server's
            Disconnect();
        }
        _server = server;
    }

    void AgentChatRunner::Connect(AgentChatSettings settings) {
        _settings = std::move(settings);
        _connected = true;
        _seenVersion.reset();  // a message may wait already
        PublishStatus();
        WakeMainLoop();
    }

    void AgentChatRunner::Disconnect() {
        if (!_connected) {
            return;
        }
        EndRun();
        _connected = false;
        Session().DetachAgent();
    }

    Optional<String> AgentChatRunner::FindAgentProgram(String& problem) const {
        const String name = _settings.command.empty() ? String() : _settings.command.front();
        Optional<String> program = FindProgram(StringView(name));
        if (!program) {
            problem = Format("the program '{}' is not found: install Claude Code and log in (`claude`), or name it in \"command\" of {} in the editor's user folder", name, kAgentChatSettingsFile);
        }
        return program;
    }

    void AgentChatRunner::PublishStatus() {
        AgentChatSidecarStatus status;
        status.backend = String(kBackendName.data(), kBackendName.size());
        if (_run) {
            status.state = AgentChatSidecarState::Busy;
        } else {
            status.state = FindAgentProgram(status.reason) ? AgentChatSidecarState::Ready : AgentChatSidecarState::NotConfigured;
        }
        Session().AttachAgent(std::move(status));
    }

    void AgentChatRunner::Update() {
        if (!_connected) {
            return;
        }
        if (_run) {
            Follow();
        }
        if (!_seenVersion || *_seenVersion != Session().GetVersion()) {
            TakeWork();
            _seenVersion = Session().GetVersion();
        }
    }

    void AgentChatRunner::TakeWork() {
        AgentChatSession& session = Session();
        // Ended from outside (a report over the control API): its program goes
        if (_run && (session.GetTurn().id != _run->turn || session.GetTurn().state != AgentChatTurnState::Running)) {
            EndRun();
            PublishStatus();
        }
        const AgentChatPollAnswer work = session.TakeWork();
        if (work.reset) {
            _conversation.clear();
        }
        if (work.cancel && _run && !_run->cancelled) {
            Cancel();
        }
        if (work.request) {
            Start(work.request->turn, work.request->text);
        }
    }

    void AgentChatRunner::Start(uint32_t turn, const String& text) {
        String problem;
        const Optional<String> program = FindAgentProgram(problem);
        if (program && _server == nullptr) {
            problem = String(kNoServerError.data(), kNoServerError.size());
        }
#if BE_WITH_REMOTE_CONTROL
        if (problem.empty()) {
            _run = MakeUnique<Run>(turn, StringView(_server->GetTable().GetServerName()));
            if (Optional<String> failure = Launch(*_run, *program, text)) {
                problem = std::move(*failure);
                EndRun();
            }
        }
#endif
        PublishStatus();
        if (!problem.empty()) {
            Session().FinishTurn(turn, AgentChatTurnState::Failed, StringView(problem), {});
        }
    }

    Optional<String> AgentChatRunner::Launch(Run& run, const String& program, const String& text) {
#if BE_WITH_REMOTE_CONTROL
        if (!_server->IsRunning()) {
            return String(kNoServerError.data(), kNoServerError.size());
        }
        const String workingDirectory = _setup.workingDirectory.empty() ? NeutralFolder() : _setup.workingDirectory;
        if (workingDirectory.empty()) {
            return String("there is no system temp folder for the program to run in");
        }
        if (const auto made = CreateDirectories(workingDirectory); !made) {
            return made.error();
        }
        String configDirectory = _setup.configDirectory;
        if (configDirectory.empty()) {
            const Path folder = EditorUserDirectory();
            configDirectory = folder.Empty() ? workingDirectory : String(folder.View().data(), folder.View().size());
        }

        const String token = _server->BeginTurn(AgentChatSession::kClientName, AgentChatGroupLabel(StringView(text)));
        std::random_device random;
        const Path configFile = Path(configDirectory) / Format("agent-mcp-{:08x}.json", static_cast<uint32_t>(random()));
        run.configFile = String(configFile.View().data(), configFile.View().size());
        const String url = Format("http://127.0.0.1:{}/mcp", _server->GetPort());
        const String config = MakeClaudeMcpConfig(StringView(_server->GetTable().GetServerName()), StringView(url), StringView(token));
        if (const auto written = WritePrivateFile(run.configFile, config); !written) {
            return Format("the settings of the run cannot be written: {}", written.error());
        }

        AgentChatClaudeRun command;
        command.command = _settings.command;
        command.command.front() = program;
        command.workingDirectory = workingDirectory;
        command.mcpConfigFile = run.configFile;
        command.model = _settings.model;
        command.maxBudgetUsd = _settings.maxBudgetUsd;
        command.sessionId = _conversation;
        command.text = text;
        ChildProcessOptions options = BuildClaudeProcess(_server->GetTable(), command);
        options.onActivity = [] { WakeMainLoop(); };
        auto process = ChildProcess::Start(std::move(options));
        if (!process) {
            return Format("cannot start '{}': {}", program, process.error());
        }
        run.process = std::move(*process);
        return std::nullopt;
#else
        return String(kNoServerError.data(), kNoServerError.size());
#endif
    }

    void AgentChatRunner::Cancel() {
        _run->cancelled = true;
#if BE_WITH_REMOTE_CONTROL
        // The token dies with the Stop, not when the program is gone
        if (_server != nullptr) {
            _server->EndTurn();
        }
#endif
        _run->process->Terminate();
    }

    void AgentChatRunner::Follow() {
        const Optional<int> exitCode = _run->process->Poll(_lines);
        for (const String& line : _lines) {
            _events.clear();
            _run->parser.Feed(StringView(line), _events);
            for (const AgentChatStreamEvent& event : _events) {
                Report(event);
            }
        }
        if (exitCode) {
            Finish(*exitCode);
        }
    }

    void AgentChatRunner::Report(const AgentChatStreamEvent& event) {
        if (const auto* const delta = std::get_if<AgentChatTextDelta>(&event)) {
            Session().AppendDelta(_run->turn, StringView(delta->text));
        } else if (const auto* const tool = std::get_if<AgentChatToolCall>(&event)) {
            const Optional<StringView> summary = tool->summary.empty() ? Optional<StringView>() : Optional<StringView>(StringView(tool->summary));
            Session().ReportTool(_run->turn, StringView(tool->call), StringView(tool->name), tool->state, summary);
        } else if (const auto* const usage = std::get_if<AgentChatUsage>(&event)) {
            _run->usage = *usage;
        }
    }

    void AgentChatRunner::Finish(int exitCode) {
        const AgentChatStreamParser& parser = _run->parser;
        AgentChatTurnState end = AgentChatTurnState::Done;
        String error;
        if (_run->cancelled) {
            end = AgentChatTurnState::Cancelled;
        } else if (parser.GetError()) {
            end = AgentChatTurnState::Failed;
            error = *parser.GetError();
        } else if (!parser.IsFinished()) {
            end = AgentChatTurnState::Failed;
            error = Format("the claude program ended with code {} and no result", exitCode);
            String tail = _run->process->GetErrorTail();
            if (tail.empty()) {
                tail = parser.GetStrayText();
            }
            if (!tail.empty()) {
                AppendFormat(error, ": {}", tail);
            }
        }
        // The program keeps the conversation from its first output on, so a stopped turn can be gone on with
        const bool kept = end == AgentChatTurnState::Done || (end == AgentChatTurnState::Cancelled && parser.HasOutput());
        if (kept && !parser.GetSessionId().empty()) {
            _conversation = parser.GetSessionId();
        }
        const uint32_t turn = _run->turn;
        const AgentChatUsage usage = _run->usage;
        EndRun();
        PublishStatus();
        Session().FinishTurn(turn, end, StringView(error), usage);
    }

    void AgentChatRunner::EndRun() {
        if (!_run) {
            return;
        }
#if BE_WITH_REMOTE_CONTROL
        if (_server != nullptr) {
            _server->EndTurn();
        }
#endif
        if (!_run->configFile.empty()) {
            // Missing when it was never written
            [[maybe_unused]] const auto removed = RemoveFile(_run->configFile);
        }
        _run.reset();
    }

    Optional<String> AgentChatRunner::IssueSetup() {
#if BE_WITH_REMOTE_CONTROL
        if (_server != nullptr && _server->IsRunning()) {
            const McpServer::IssuedClient client = _server->IssueClient(kSetupClientPrefix);
            return MakeMcpSetupText(_server->GetPort(), client.token);
        }
#endif
        return std::nullopt;
    }

    Optional<AgentChatTerminalEnvironment> AgentChatRunner::IssueTerminalEnvironment() {
#if BE_WITH_REMOTE_CONTROL
        if (_server != nullptr && _server->IsRunning()) {
            McpServer::IssuedClient client = _server->IssueClient(kTerminalClientPrefix);
            return AgentChatTerminalEnvironment{Format("http://127.0.0.1:{}/mcp", _server->GetPort()), std::move(client.token), std::move(client.name)};
        }
#endif
        return std::nullopt;
    }

    bool AgentChatRunner::RevokeTerminalClient(StringView name) {
#if BE_WITH_REMOTE_CONTROL
        // The prefix and the dash: `terminal-3`, not `terminals-3` or the chat's `agent-3`
        const bool isTerminalClient = name.size() > kTerminalClientPrefix.size() && name.starts_with(kTerminalClientPrefix) && name[kTerminalClientPrefix.size()] == '-';
        if (isTerminalClient && _server != nullptr) {
            return _server->RevokeClient(name);
        }
#else
        static_cast<void>(name);
#endif
        return false;
    }

}  // namespace BECore
