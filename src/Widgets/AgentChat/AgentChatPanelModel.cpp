#include "AgentChatPanelModel.h"

#include <BECore/Clipboard/Clipboard.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/SceneManager.h>
#include <Events/ApplicationEvents.h>
#include <Generated/AgentChatPanelModel.gen.hpp>
#include <Widgets/AgentChat/AgentChatLaunch.h>
#include <Widgets/AgentChat/AgentChatRunner.h>
#include <Widgets/AgentChat/AgentChatSession.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorHost.h>
#include <Widgets/EditorLayout/EditorLayoutKind.h>
#include <Widgets/EditorLayout/EditorSettings.h>
#include <Widgets/Feedback/ToastEvents.h>
#include <Widgets/RemoteEditor/RemoteSessionRegistry.h>
#include <Widgets/Viewport/ViewportEvents.h>
#include <chrono>

namespace BECore {

    namespace {

        constexpr StringView kNotConnectedText = "Agent not connected";
        constexpr StringView kStartingText = "Starting the agent...";
        constexpr StringView kReadyText = "Agent ready";
        constexpr StringView kBusyText = "Agent busy";
        constexpr StringView kNotConfiguredText = "Agent not configured";
        constexpr StringView kUsagePrefix = "Last turn: ";
        constexpr StringView kUsageSeparator = ", ";
        constexpr StringView kBridgeLog = "agentchat-bridge.log";
        constexpr StringView kControlFailedText = "The control API did not start (the Console says why).";
        constexpr StringView kMcpFailedText = "The MCP server did not start (the Console says why).";
        constexpr StringView kCopiedText = "Copied the setup: run it in a terminal to connect your own claude. It holds a secret token of its own";
        constexpr StringView kNoSetupText = "There is no setup: the editor's MCP server is not running. Start MCP first (the Console says why it did not start)";
        constexpr StringView kMcpOffText = "MCP: off";
        constexpr StringView kNothingToRevertText = "Nothing to revert now: the agent's turn is not the newest step of the open scene's history (use Undo or the History panel)";
        constexpr StringView kNoSelectionText = "Select a node in the Scene Editor first";
        constexpr StringView kAttachOpen = " [selected: ";
        constexpr StringView kNoRoomForCitationText = "The message has no room for what it is about: shorten it, or drop the citation";
        constexpr uint8_t kPickButton = 0;  ///< the left button of a mouse, and a tap
        /// Paths named in the attached line; the others are only counted, so a selection of a hundred nodes stays a line
        constexpr size_t kMaxAttachedPaths = 8;
        /// What follows the last path: " (+18446744073709551615 more)]" at the longest
        constexpr size_t kAttachTailReserve = 32;

        double SteadySeconds() {
            return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
        }

        bool LaunchEngineBridge(uint16_t port, String& error) {
            const Vector<Path> layers = CoreManager::GetFileSystem().GetMountLayers(MountPoints::config);
            const auto script = FindAgentChatBridge(layers);
            if (!script) {
                error = Format("no {} under the content roots (a packaged build?)", kAgentChatBridgeScript);
                return false;
            }
            return LaunchAgentChatBridge(*script, port, EditorUserDirectory() / kBridgeLog, error);
        }

        std::expected<AgentChatSettings, String> LoadEditorAgentSettings() {
            const Path folder = EditorUserDirectory();
            return LoadAgentChatSettings(folder.Empty() ? Path() : folder / kAgentChatSettingsFile);
        }

        /// A node's name in the attached line: its `scene_tree` path, or its id when no path names it
        String NameOfSelected(const SceneSelectedNode& node) {
            return node.path.empty() ? Format("id {}", node.id) : node.path;
        }

        /// The name of the selected node at @p at; the canvas element a pick hit goes with the primary, the last one, when @p element asks for it
        String CitedName(const SceneSelectionRead& selection, size_t at, bool element) {
            String name = NameOfSelected(selection.nodes[at]);
            if (element && selection.hasUIElement && at + 1 == selection.nodes.size()) {
                AppendFormat(name, " (element {})", selection.uiName);
            }
            return name;
        }

        /// A message of spaces and line breaks only is no message
        bool HasText(const String& text) {
            for (const char c : text) {
                if (c != ' ' && c != '\t' && c != '\n' && c != '\r') {
                    return true;
                }
            }
            return false;
        }

        AgentChatServiceLine LineOf(const AgentChatSession& session, bool starting) {
            if (!session.IsServiceConnected()) {
                return starting ? AgentChatServiceLine::Starting : AgentChatServiceLine::NotConnected;
            }
            switch (session.GetSidecar().state) {
                case AgentChatSidecarState::Ready:
                    return AgentChatServiceLine::Ready;
                case AgentChatSidecarState::Busy:
                    return AgentChatServiceLine::Busy;
                case AgentChatSidecarState::NotConfigured:
                    break;
            }
            return AgentChatServiceLine::NotConfigured;
        }

        void SetServiceText(String& text, AgentChatServiceLine line, const AgentChatSidecarStatus& sidecar) {
            text.clear();
            switch (line) {
                case AgentChatServiceLine::NotConnected:
                    text.append(kNotConnectedText.data(), kNotConnectedText.size());
                    break;
                case AgentChatServiceLine::Starting:
                    text.append(kStartingText.data(), kStartingText.size());
                    break;
                case AgentChatServiceLine::Ready:
                    text.append(kReadyText.data(), kReadyText.size());
                    break;
                case AgentChatServiceLine::Busy:
                    text.append(kBusyText.data(), kBusyText.size());
                    break;
                case AgentChatServiceLine::NotConfigured:
                    text.append(kNotConfiguredText.data(), kNotConfiguredText.size());
                    if (!sidecar.reason.empty()) {
                        AppendFormat(text, ": {}", sidecar.reason);
                    }
                    break;
            }
        }

        /// The line Attach selection and a citation append, the primary first and then the others from the latest: the paths that fit @p room bytes (at most
        /// `kMaxAttachedPaths`) and how many are left out; empty when not even one fits. @p element names the canvas element after the primary
        String AttachedLine(const SceneSelectionRead& selection, size_t room, bool element) {
            String line;
            size_t named = 0;
            for (size_t at = selection.nodes.size(); at > 0 && named < kMaxAttachedPaths; --at) {
                const String name = CitedName(selection, at - 1, element);
                const size_t separator = named == 0 ? 0 : 2;
                if (kAttachOpen.size() + line.size() + separator + name.size() + kAttachTailReserve > room) {
                    break;
                }
                if (named != 0) {
                    line.append(", ");
                }
                line.append(name);
                ++named;
            }
            if (named == 0) {
                return String();
            }
            String result(kAttachOpen.data(), kAttachOpen.size());
            result.append(line);
            if (named < selection.count) {
                AppendFormat(result, " (+{} more)", selection.count - named);
            }
            result.push_back(']');
            return result;
        }

    }  // namespace

    TypedRef AgentChatPanelModel::GetObject() {
        return TypedRef::Of(_view);
    }

    void AgentChatPanelModel::SetServices(AgentChatPanelServices services) {
        _services = std::move(services);
        _seen = false;
    }

    AgentChatSession& AgentChatPanelModel::GetSession() const {
        return _services.session != nullptr ? *_services.session : AgentChatSession::GetInstance();
    }

    ControlServerStatus AgentChatPanelModel::ControlStatus() {
        if (_services.controlStatus) {
            return _services.controlStatus();
        }
        ControlService& control = _services.control != nullptr ? *_services.control : CoreManager::GetControlService();
        return control.GetServerStatus();
    }

    ControlServerStatus AgentChatPanelModel::McpStatus() {
        if (_services.mcpStatus) {
            return _services.mcpStatus();
        }
        ControlService& control = _services.control != nullptr ? *_services.control : CoreManager::GetControlService();
        return control.GetMcpStatus();
    }

    AgentChatRunner& AgentChatPanelModel::Runner() const {
        return _services.runner != nullptr ? *_services.runner : AgentChatRunner::GetInstance();
    }

    void AgentChatPanelModel::StartMcpServer() {
        if (_services.startMcp) {
            _services.startMcp();
        } else {
            ApplicationEvents::StartMcpServerRequestEvent::Emit();
        }
    }

    void AgentChatPanelModel::StopMcp() {
        // A runner that waited for the server must not connect to the next one the person starts
        _runnerWaitsForMcp = false;
        _stale = true;
        if (_services.stopMcp) {
            _services.stopMcp();
        } else {
            ApplicationEvents::StopMcpServerRequestEvent::Emit();
        }
    }

    double AgentChatPanelModel::Now() {
        return _services.clock ? _services.clock() : SteadySeconds();
    }

    void AgentChatPanelModel::Initialize() {
        GetSession().RegisterControl(_services.control != nullptr ? *_services.control : CoreManager::GetControlService());
        _slots.Register();
        Subscribe<ViewportEditClickEvent, &AgentChatPanelModel::OnViewportClick>(this);
        Update();
    }

    bool AgentChatPanelModel::IsStarting() {
        return _bridgeStartedAt >= 0.0 && Now() - _bridgeStartedAt < kBridgeStartSeconds;
    }

    void AgentChatPanelModel::StartBridge(uint16_t port) {
        _bridgeError.clear();
        _stale = true;
        const bool launched = _services.launchBridge ? _services.launchBridge(port, _bridgeError) : LaunchEngineBridge(port, _bridgeError);
        if (launched) {
            _bridgeStartedAt = Now();
        }
    }

    Scene* AgentChatPanelModel::FindRevertScene() const {
        if (GetSession().IsTurnInWork() || RemoteSessionRegistry::GetInstance().GetRemote() != nullptr) {
            return nullptr;
        }
        const SceneManager* const scenes = CoreManager::FindSceneManager();
        Scene* const scene = scenes != nullptr ? scenes->GetActiveScene() : nullptr;
        if (scene == nullptr) {
            return nullptr;
        }
        // An open group makes the control gate refuse undo, and its step does not exist yet
        const SceneEditHistory& history = CoreManager::GetSceneEditHistory();
        if (!history.IsBoundTo(*scene) || history.GetOpenGroup() != nullptr) {
            return nullptr;
        }
        const CommandHistory& steps = history.GetSteps();
        const size_t position = steps.GetPosition();
        if (position == 0 || StringView(steps.GetStep(position - 1).author) != AgentChatSession::kClientName) {
            return nullptr;
        }
        return scene;
    }

    void AgentChatPanelModel::RevertTurn() {
        Scene* const scene = FindRevertScene();
        if (scene == nullptr) {
            ShowError(kNothingToRevertText);
            return;
        }
        SceneEditHistory& history = CoreManager::GetSceneEditHistory();
        const size_t position = history.GetSteps().GetPosition();
        const String label = history.GetSteps().GetStep(position - 1).label;
        if (history.JumpTo(*scene, position - 1) == EditResult::NothingToDo) {
            ShowError(kNothingToRevertText);
            return;
        }
        EditorToastEvent::Emit(ToastLevel::Info, Format("Reverted the agent's turn: {}", label));
    }

    void AgentChatPanelModel::RunService(StringView argument) {
        if (argument == AgentChatPanelArgs::kDisconnect) {
            _bridgeWaitsForControl = false;
            _runnerWaitsForMcp = false;
            _stale = true;
            // The MCP server stays: the person's own agent may be connected to it
            if (Runner().IsConnected()) {
                Runner().Disconnect();
            } else {
                GetSession().RequestSidecarStop();
            }
        } else if (argument == AgentChatPanelArgs::kStart) {
            StartAgent();
        } else if (argument == AgentChatPanelArgs::kStartMcp) {
            _stale = true;
            StartMcpServer();
        } else if (argument == AgentChatPanelArgs::kStopMcp) {
            StopMcp();
        }
    }

    void AgentChatPanelModel::StartAgent() {
        _stale = true;
        _settingsError.clear();
        _bridgeError.clear();
        std::expected<AgentChatSettings, String> settings = _services.loadSettings ? _services.loadSettings() : LoadEditorAgentSettings();
        if (!settings) {
            _settingsError = std::move(settings.error());
            return;
        }

        if (settings->agent == AgentChatAgentKind::Claude) {
            // The next Update connects the runner once the server listens
            _runnerSettings = std::move(*settings);
            _runnerWaitsForMcp = true;
            if (!McpStatus().listening) {
                StartMcpServer();
            }
            return;
        }

        const ControlServerStatus control = ControlStatus();
        if (control.listening) {
            StartBridge(control.port);
            return;
        }
        // The sidecar talks to the editor over the control API, so Start turns it on first and the next Update starts the sidecar once it listens
        _bridgeWaitsForControl = true;
        if (_services.startControl) {
            _services.startControl();
        } else {
            ApplicationEvents::StartControlServerRequestEvent::Emit();
        }
    }

    void AgentChatPanelModel::CopySetupLine() {
        // The token is in these lines: they go to the clipboard and nowhere else, so no error or toast quotes them
        const Optional<String> setup = Runner().IssueSetup();
        const bool copied = setup && (_services.copyText ? _services.copyText(StringView(*setup)) : CoreManager::GetClipboard().SetText(StringView(*setup)));
        if (copied) {
            EditorToastEvent::Emit(ToastLevel::Info, kCopiedText);
        } else {
            ShowError(kNoSetupText);
        }
    }

    void AgentChatPanelModel::RefreshService(AgentChatServiceLine line) {
        AgentChatSession& session = GetSession();
        const bool connected = line != AgentChatServiceLine::NotConnected && line != AgentChatServiceLine::Starting;
        SetServiceText(_view.serviceText, line, session.GetSidecar());
        // A browser page starts no process and serves no socket: its sidecar, if any, comes over a bridge from outside
        const bool startsProcesses = GetEditorHost() != EditorHostKind::Browser;
        _view.canStart = startsProcesses && line == AgentChatServiceLine::NotConnected;
        _view.canDisconnect = connected;
        _view.canCopySetup = startsProcesses && BE_WITH_REMOTE_CONTROL != 0;
        _view.mcpListening = _mcpListening;
        _view.canStartMcp = _view.canCopySetup && !_mcpListening;
        _view.canStopMcp = _view.canCopySetup && _mcpListening;
        if (_mcpListening) {
            _view.mcpText = Format("MCP: listening on 127.0.0.1:{}", _mcpPort);
        } else {
            _view.mcpText.assign(kMcpOffText.data(), kMcpOffText.size());
        }
        const bool controlFailed = !_controlListening && _bridgeWaitsForControl;
        const bool mcpFailed = !_mcpListening && _runnerWaitsForMcp;
        _view.startFailed = controlFailed || mcpFailed;
        _view.startFailedText.clear();
        if (_view.startFailed) {
            const StringView text = mcpFailed ? kMcpFailedText : kControlFailedText;
            _view.startFailedText.append(text.data(), text.size());
        }
        // Shown while no sidecar polls and the panel's Start has given none: it failed to start one, or the one it started did not connect
        const bool didNotConnect = _bridgeStartedAt >= 0.0 && _bridgeError.empty() && line == AgentChatServiceLine::NotConnected;
        _view.hasByHand = startsProcesses && line == AgentChatServiceLine::NotConnected && (didNotConnect || !_bridgeError.empty());
        _view.byHandText = didNotConnect
                               ? Format("It did not connect: see {} in the editor's user folder, or run it by hand: python engine/{} --port {}", kBridgeLog, kAgentChatBridgeScript, _controlPort)
                               : Format("Run it by hand: python engine/{} --port {}", kAgentChatBridgeScript, _controlPort);
        _view.bridgeError = _settingsError.empty() ? _bridgeError : _settingsError;
        _view.hasBridgeError = !_view.bridgeError.empty() && line == AgentChatServiceLine::NotConnected;
    }

    void AgentChatPanelModel::RefreshUsage() {
        const AgentChatUsage& usage = GetSession().GetTurn().usage;
        _view.hasUsage = !usage.IsEmpty();
        _view.usageText.clear();
        if (!_view.hasUsage) {
            return;
        }
        _view.usageText.append(kUsagePrefix.data(), kUsagePrefix.size());
        bool first = true;
        const auto separate = [&] {
            if (!first) {
                _view.usageText.append(kUsageSeparator.data(), kUsageSeparator.size());
            }
            first = false;
        };
        if (usage.inputTokens) {
            separate();
            AppendFormat(_view.usageText, "{} tokens in", *usage.inputTokens);
        }
        if (usage.outputTokens) {
            separate();
            if (usage.inputTokens) {
                AppendFormat(_view.usageText, "{} out", *usage.outputTokens);
            } else {
                AppendFormat(_view.usageText, "{} tokens out", *usage.outputTokens);
            }
        }
        if (usage.costUsd) {
            separate();
            // Four decimals: a turn costs cents or less, which whole cents would show as zero
            AppendFormat(_view.usageText, "${:.4f}", *usage.costUsd);
        }
    }

    void AgentChatPanelModel::Update() {
        AgentChatSession& session = GetSession();
        session.Refresh();
        const ControlServerStatus control = ControlStatus();
        if (control.listening && _bridgeWaitsForControl) {
            _bridgeWaitsForControl = false;
            StartBridge(control.port);
        }
        const ControlServerStatus mcp = McpStatus();
        if (mcp.listening && _runnerWaitsForMcp) {
            _runnerWaitsForMcp = false;
            _stale = true;
            Runner().Connect(std::move(_runnerSettings));
        }
        const bool connected = session.IsServiceConnected();
        if (connected && _bridgeStartedAt >= 0.0) {
            _bridgeStartedAt = -1.0;
            _stale = true;
        }
        const AgentChatServiceLine line = LineOf(session, !connected && IsStarting());
        if (!_seen || _stale || session.GetVersion() != _lastVersion || line != _view.serviceLine || control.listening != _controlListening || control.port != _controlPort ||
            mcp.listening != _mcpListening || mcp.port != _mcpPort) {
            _controlListening = control.listening;
            _mcpListening = mcp.listening;
            _mcpPort = mcp.port;
            _controlPort = control.port;
            _view.serviceLine = line;
            RefreshService(line);
            RefreshUsage();
            _view.version = session.GetVersion();
            _lastVersion = session.GetVersion();
            _stale = false;
            _seen = true;
        }
        RefreshCitation();
        const bool inWork = session.IsTurnInWork();
        _view.hasMessages = !session.GetMessages().empty();
        _view.queued = session.GetTurn().state == AgentChatTurnState::Queued;
        _view.canSend = !inWork && HasText(_view.input);
        _view.canStop = inWork;
        _view.canClear = !inWork && _view.hasMessages;
        const ISceneEditorHost* const host = SceneEditorHostRegistry::GetInstance().Get();
        _view.canAttach = !inWork && host != nullptr && host->GetInspected().hasSelection;
        _view.canRevert = FindRevertScene() != nullptr;
    }

    void AgentChatPanelModel::ShowError(StringView text) const {
        EditorToastEvent::Emit(ToastLevel::Warning, text);
    }

    void AgentChatPanelModel::SendTyped() {
        if (!HasText(_view.input)) {
            return;
        }
        // A pick of this frame is part of the message too
        RefreshCitation();
        String cited;
        if (_view.hasCitation) {
            const size_t used = _view.input.size();
            const size_t room = used < AgentChatSession::kMaxMessageBytes ? AgentChatSession::kMaxMessageBytes - used : 0;
            const String line = AttachedLine(_citation, room, true);
            if (line.empty()) {
                ShowError(kNoRoomForCitationText);
                return;
            }
            cited = _view.input;
            cited.append(line);
        }
        const String& message = _view.hasCitation ? cited : _view.input;
        const std::expected<uint32_t, ControlError> sent = GetSession().Send(StringView(message.data(), message.size()));
        if (!sent) {
            ShowError(StringView(sent.error().message.data(), sent.error().message.size()));
            return;
        }
        _view.input.clear();
        DropCitation();
    }

    void AgentChatPanelModel::OnViewportClick(const ViewportEditClickEvent& event) {
        // The Scene Editor picks in its own handler of this event, so what it selected is read at the next Update
        if (event.button == kPickButton && GetActiveEditorLayout() == EditorLayoutKind::Chat) {
            _pickPending = true;
        }
    }

    void AgentChatPanelModel::RefreshCitation() {
        if (GetActiveEditorLayout() != EditorLayoutKind::Chat) {
            DropCitation();
            return;
        }
        ISceneEditorHost* const host = SceneEditorHostRegistry::GetInstance().Get();
        if (_pickPending) {
            _pickPending = false;
            SetCitation(host != nullptr ? host->ReadSelection() : SceneSelectionRead{});
            return;
        }
        if (!_view.hasCitation) {
            return;
        }
        for (const SceneSelectedNode& node : _citation.nodes) {
            if (host == nullptr || !host->IsNodeAlive(node.id)) {
                DropCitation();
                return;
            }
        }
    }

    void AgentChatPanelModel::SetCitation(SceneSelectionRead selection) {
        if (selection.nodes.empty()) {
            DropCitation();
            return;
        }
        _citation = std::move(selection);
        _view.hasCitation = true;
        _view.citationText = Format("About: {}", CitedName(_citation, _citation.nodes.size() - 1, true));
        if (_citation.count > 1) {
            AppendFormat(_view.citationText, " +{} more", _citation.count - 1);
        }
    }

    void AgentChatPanelModel::DropCitation() {
        _pickPending = false;
        if (!_view.hasCitation) {
            return;
        }
        _view.hasCitation = false;
        _view.citationText.clear();
        _citation = SceneSelectionRead{};
    }

    void AgentChatPanelModel::AttachSelection() {
        ISceneEditorHost* const host = SceneEditorHostRegistry::GetInstance().Get();
        const SceneSelectionRead selection = host != nullptr ? host->ReadSelection() : SceneSelectionRead{};
        if (selection.nodes.empty()) {
            ShowError(kNoSelectionText);
            return;
        }
        const size_t used = _view.input.size();
        const size_t room = used < AgentChatSession::kMaxMessageBytes ? AgentChatSession::kMaxMessageBytes - used : 0;
        const String line = AttachedLine(selection, room, false);
        if (line.empty()) {
            ShowError("The message has no room for the selection");
            return;
        }
        _view.input.append(line);
    }

    bool AgentChatPanelModel::RunCommand(StringView id, StringView argument) {
        const PoolString send = EditorCommandIds::kAgentChatSend;
        const PoolString stop = EditorCommandIds::kAgentChatStop;
        const PoolString clear = EditorCommandIds::kAgentChatClear;
        const PoolString service = EditorCommandIds::kAgentChatService;
        const PoolString attach = EditorCommandIds::kAgentChatAttachSelection;
        const PoolString revert = EditorCommandIds::kAgentChatRevert;
        const PoolString dropCitation = EditorCommandIds::kAgentChatDropCitation;
        const PoolString copySetup = EditorCommandIds::kAgentChatCopySetup;
        if (id == send.ToStringView()) {
            SendTyped();
        } else if (id == stop.ToStringView()) {
            GetSession().Stop();
        } else if (id == clear.ToStringView()) {
            if (!GetSession().Clear()) {
                ShowError("Stop the turn in work before clearing the conversation");
            } else {
                DropCitation();
            }
        } else if (id == service.ToStringView()) {
            RunService(argument);
        } else if (id == attach.ToStringView()) {
            AttachSelection();
        } else if (id == revert.ToStringView()) {
            RevertTurn();
        } else if (id == dropCitation.ToStringView()) {
            DropCitation();
        } else if (id == copySetup.ToStringView()) {
            CopySetupLine();
        } else {
            return false;
        }
        Update();
        return true;
    }

}  // namespace BECore
