#include "ControlServerHost.h"

#include <Apps/AppManager.h>
#include <BECore/Application/RunMode.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Control/ControlSettings.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/MainWindow/IMainWindow.h>
#include <BECore/Mcp/McpTable.h>
#include <BECore/Widgets/WidgetManager.h>
#include <Events/ApplicationEvents.h>
#include <chrono>
#if BE_WITH_REMOTE_CONTROL
#include <RemoteControl/McpServer.h>
#include <RemoteControl/WebSocketServer.h>
#endif
#if BE_WITH_EDITOR
#include <Widgets/EditorLayout/EditorSettings.h>
#include <Widgets/McpConnect/McpConnectHost.h>
#endif

namespace BECore {

    namespace {

#if BE_WITH_REMOTE_CONTROL
        /// How long an answer of the control API has to leave before the server is stopped
        constexpr std::chrono::milliseconds kControlFlushLimit{2'000};
#endif

#if BE_WITH_REMOTE_CONTROL && BE_WITH_EDITOR
        /// In the editor's folder of the person: what the MCP clients post with
        constexpr StringView kMcpTokenFile = "mcp-token";
        /// Under the editor's folder: the journal of the MCP calls
        constexpr StringView kMcpJournalFolder = "journal";
#endif

    }  // namespace

    ControlServerHost::ControlServerHost() = default;
    ControlServerHost::~ControlServerHost() = default;

    void ControlServerHost::SubscribeToRequests() {
#if BE_WITH_REMOTE_CONTROL
        Subscribe<ApplicationEvents::StartControlServerRequestEvent, &ControlServerHost::OnStartControlServerRequest>(this);
#endif
#if BE_WITH_REMOTE_CONTROL && BE_WITH_EDITOR
        Subscribe<ApplicationEvents::StartMcpServerRequestEvent, &ControlServerHost::OnStartMcpServerRequest>(this);
        Subscribe<ApplicationEvents::StopMcpServerRequestEvent, &ControlServerHost::OnStopMcpServerRequest>(this);
#endif
    }

    void ControlServerHost::CommitIdleGroups() {
#if BE_WITH_REMOTE_CONTROL && BE_WITH_EDITOR
        if (_mcpServer) {
            _mcpServer->CommitIdleGroups(std::chrono::steady_clock::now());
        }
#endif
    }

    void ControlServerHost::PublishStatus() {
#if BE_WITH_REMOTE_CONTROL
        if (_controlServer) {
            CoreManager::GetControlService().SetServerStatus({_controlServer->IsRunning(), _controlServer->GetPort(), _controlServer->GetClientCount()});
        }
#endif
    }

    void ControlServerHost::Stop() {
#if BE_WITH_REMOTE_CONTROL && BE_WITH_EDITOR
        // Its connections wait for the main thread: it stops before ControlService::Shutdown (OnApplicationDeinit)
        StopMcpServer();
#endif
#if BE_WITH_REMOTE_CONTROL
        // The transport stops before ControlService::Shutdown (OnApplicationDeinit), as Control/CLAUDE.md asks
        if (_controlServer) {
            _controlServer->Flush(kControlFlushLimit);  // the call that asked to quit has its answer queued
            _controlServer->Stop();
            _controlServer.reset();
            CoreManager::GetControlService().SetServerStatus({});
        }
#endif
    }

    void ControlServerHost::SuspendForRelaunch([[maybe_unused]] bool keepControlPort, [[maybe_unused]] EditorRelaunch& relaunch, [[maybe_unused]] Vector<EnvironmentVariable>& environment) {
#if BE_WITH_REMOTE_CONTROL
        if (_controlServer) {
            if (keepControlPort) {
                relaunch.controlPort = _controlServer->GetPort();
            }
            _controlServer->Flush(kControlFlushLimit);
        }
        _suspendedControlPort = _controlServer ? _controlServer->GetPort() : uint16_t{0};
#if BE_WITH_EDITOR
        if (_mcpServer) {
            _suspendedMcpPort = _mcpServer->GetPort();
            relaunch.mcpPort = _suspendedMcpPort;
            environment.push_back({String(kMcpHandoverVariable.data(), kMcpHandoverVariable.size()), MakeMcpHandoverText(_mcpServer->ExportHandover())});
        }
#endif
        // Stopped before the new program binds the ports. The objects stay: a start that fails takes them up again, with their tokens
        if (_controlServer) {
            _controlServer->Stop();
        }
#if BE_WITH_EDITOR
        if (_mcpServer) {
            _mcpServer->Stop();
        }
#endif
#endif
    }

    void ControlServerHost::ResumeAfterFailedRelaunch() {
#if BE_WITH_REMOTE_CONTROL
        if (_controlServer && !_controlServer->Start(_suspendedControlPort)) {
            LOG_ERROR("Control API: not listening on port {} again", _suspendedControlPort);
            _controlServer.reset();
            CoreManager::GetControlService().SetServerStatus({});
        }
#endif
#if BE_WITH_REMOTE_CONTROL && BE_WITH_EDITOR
        if (_mcpServer && !_mcpServer->Start(_suspendedMcpPort)) {
            LOG_ERROR("MCP: not listening on port {} again", _suspendedMcpPort);
            StopMcpServer();
        }
#endif
    }

#if BE_WITH_REMOTE_CONTROL
    bool ControlServerHost::StartControlServer(uint16_t port) {
        _controlServer = MakeUnique<WebSocketServer>(CoreManager::GetControlService());
        const auto started = _controlServer->Start(port);
        if (!started) {
            LOG_ERROR("Control API: {}", started.error().message);
            _controlServer.reset();
            return false;
        }
        return true;
    }

    void ControlServerHost::OnStartControlServerRequest() {
        if (_controlServer || _headless) {
            return;
        }
        if (!_allowed) {
            LOG_WARNING("Control API: not available in this build");
            return;
        }
        // The default port first, so a client that knows it (an agent, the MCP server) finds the editor; another process may hold it
        if (StartControlServer(kDefaultControlPort) || StartControlServer(0)) {
            LOG_INFO("Control API: started on request on port {}", _controlServer->GetPort());
            PublishStatus();
        }
    }
#endif

#if BE_WITH_REMOTE_CONTROL && BE_WITH_EDITOR
    bool ControlServerHost::StartMcpServer(Optional<uint16_t> port) {
        const FileSystem& fileSystem = CoreManager::GetFileSystem();
        const IntrusivePtr<IMainWindow>& window = CoreManager::GetMainWindow();
        const IApp* app = AppManager::GetInstance().GetSelected();
        const McpAppIdentity identity = ReadMcpAppIdentity(fileSystem.GetContentRoots(), fileSystem.GetProgramRoots(), window ? window->GetConfiguredTitle() : StringView(),
                                                           app != nullptr ? app->GetName().ToStringView() : StringView());
        auto table = McpTable::LoadEngine(fileSystem, identity);
        if (!table) {
            LOG_ERROR("MCP: {}", table.error());
            return false;
        }
        const Path folder = EditorUserDirectory();
        McpServerSettings settings;
        settings.token = LoadOrCreateMcpToken(folder.Empty() ? Path() : folder / kMcpTokenFile, _handover ? StringView(_handover->token) : StringView());
        if (!folder.Empty()) {
            settings.journal.folder = String((folder / kMcpJournalFolder).View());
        }
        auto server = MakeUnique<McpServer>(CoreManager::GetControlService(), std::move(*table), std::move(settings));
        if (_handover) {
            server->RestoreClients(*_handover);  // before the port is open, so that the first request of such a client is admitted
        }

        auto started = server->Start(port.value_or(kDefaultMcpPort));
        if (!started && !port) {
            started = server->Start(0);  // another program, or another editor, holds the default one
        }
        if (!started) {
            LOG_ERROR("MCP: {}", started.error().message);
            return false;
        }
        _mcpServer = std::move(server);
        _handover.reset();  // a server started after a Stop MCP admits none of them
        McpConnectHost::GetInstance().SetServer(_mcpServer.get());
        CoreManager::GetControlService().SetMcpStatus({.listening = true, .port = *started});
        LOG_INFO("MCP: listening on http://127.0.0.1:{}/mcp", *started);
        return true;
    }

    void ControlServerHost::OnStartMcpServerRequest() {
        if (_mcpServer) {
            return;
        }
        if (CoreManager::GetWidgetManager().GetMode() != RunMode::Editor) {
            LOG_WARNING("MCP: not started, the Play run mode has no editor to serve");
            return;
        }
        StartMcpServer(std::nullopt);
    }

    void ControlServerHost::StopMcpServer() {
        if (!_mcpServer) {
            return;
        }
        McpConnectHost::GetInstance().SetServer(nullptr);
        _mcpServer.reset();
        CoreManager::GetControlService().SetMcpStatus({});
    }

    void ControlServerHost::OnStopMcpServerRequest() {
        if (!_mcpServer) {
            return;
        }
        StopMcpServer();
        LOG_INFO("MCP: stopped");
    }

    void ControlServerHost::AutostartMcp() {
        const Path folder = EditorUserDirectory();
        if (folder.Empty()) {
            return;
        }
        EditorSettings settings(folder);
        settings.Load();
        if (settings.GetPreferences().autostartMcp) {
            // A failure to listen is in the log already: the editor is no worse off without the server
            StartMcpServer(std::nullopt);
        }
    }
#endif

}  // namespace BECore
