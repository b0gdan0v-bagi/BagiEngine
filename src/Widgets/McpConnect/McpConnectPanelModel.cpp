#include "McpConnectPanelModel.h"

#include <BECore/Clipboard/Clipboard.h>
#include <BECore/Control/ControlSettings.h>
#include <BECore/GameManager/CoreManager.h>
#include <Events/ApplicationEvents.h>
#include <Generated/McpConnectPanelModel.gen.hpp>
#include <Widgets/Console/ConsolePanelModel.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorHost.h>
#include <Widgets/EditorLayout/EditorSettings.h>
#include <Widgets/EditorLayout/IEditorLayoutHost.h>
#include <Widgets/Feedback/ToastEvents.h>
#include <Widgets/McpConnect/McpConnectHost.h>
#include <chrono>
#if BE_WITH_REMOTE_CONTROL
#include <RemoteControl/McpServer.h>
#endif

namespace BECore {

    namespace {

        /// The client of the token in the file `mcp-token`, which an agent may have in its profile: no button of this panel ends it
        constexpr StringView kLastingClient = "mcp";
        /// The prefix of a client made for a setup text; the chat's `IssueSetup` uses the same
        constexpr StringView kSetupClientPrefix = "agent";
        constexpr double kPollSeconds = 1.0;

        constexpr StringView kStatusOff = "MCP: off";
        constexpr StringView kStatusListening = "MCP: listening";
        constexpr StringView kLastingTip = "The lasting client: its token is the file mcp-token, so it cannot be revoked here (delete the file and restart MCP for a new one)";
        constexpr StringView kIssuedTip = "A client made by Copy setup or a Terminal tab: Revoke ends its token";
        constexpr StringView kNoServerText = "MCP is off: press Start MCP first";
        constexpr StringView kNotCopiedText = "The setup text could not be copied, so its client was revoked";
        constexpr StringView kLastingRefusal = "The client mcp has the token of the file mcp-token: it cannot be revoked here";

        /// A cell is written only when it differs, so a poll that finds nothing new changes nothing and allocates nothing
        void Assign(String& target, StringView value) {
            if (StringView(target) != value) {
                target.assign(value.data(), value.size());
            }
        }

        template <typename T>
        void AssignValue(T& target, T value) {
            if (target != value) {
                target = value;
            }
        }

        const McpConnectClientStat* FindStat(const Vector<McpConnectClientStat>& stats, StringView name) {
            for (const McpConnectClientStat& stat : stats) {
                if (stat.name == name) {
                    return &stat;
                }
            }
            return nullptr;
        }

        void FillRow(McpConnectClientRow& row, StringView name, const McpConnectClientStat* stat, bool canRevoke) {
            Assign(row.name, name);
            Assign(row.nameTip, canRevoke ? kIssuedTip : kLastingTip);
            AssignValue(row.canRevoke, canRevoke);
            if (stat == nullptr) {
                Assign(row.lastCallText, "never");
                Assign(row.toolText, StringView());
                AssignValue(row.calls, 0u);
                AssignValue(row.errors, 0u);
                Assign(row.errorText, StringView());
            } else {
                const String age = FormatMcpCallAge(stat->ageSeconds);
                Assign(row.lastCallText, age);
                Assign(row.toolText, stat->lastTool);
                AssignValue(row.calls, stat->calls);
                AssignValue(row.errors, stat->errors);
                Assign(row.errorText, stat->lastError);
            }
            AssignValue(row.hasError, row.errors > 0);
            AssignValue(row.errorStyle, row.hasError ? PanelTextStyle::Error : PanelTextStyle::Disabled);
        }

#if BE_WITH_REMOTE_CONTROL
        McpServer* Server() {
            return McpConnectHost::GetInstance().GetServer();
        }
#endif

    }  // namespace

    Array<PoolString, 5> McpConnectPanelModel::GetCommands() {
        using namespace EditorCommandIds;
        return {{kMcpConnectStart, kMcpConnectStop, kMcpConnectCopySetup, kMcpConnectRevoke, kMcpConnectShowCalls}};
    }

    void McpConnectPanelModel::SetServices(McpConnectPanelServices services) {
        _services = std::move(services);
    }

    void McpConnectPanelModel::Initialize() {
        _view.supported = BE_WITH_REMOTE_CONTROL != 0 && GetEditorHost() != EditorHostKind::Browser;
        _view.projectNote.assign(kMcpConnectProjectNote.data(), kMcpConnectProjectNote.size());
        for (const McpConnectAgent agent : EnumUtils<McpConnectAgent>::Values()) {
            const StringView label = GetMcpConnectAgentLabel(agent);
            _view.agentItems.emplace_back(label.data(), label.size());
        }
        _slots.Register();
    }

    TypedRef McpConnectPanelModel::GetObject() {
        return TypedRef::Of(_view);
    }

    double McpConnectPanelModel::Now() {
        if (_services.clock) {
            return _services.clock();
        }
        return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }

    McpConnectStatus McpConnectPanelModel::Status() {
        if (_services.status) {
            return _services.status();
        }
#if BE_WITH_REMOTE_CONTROL
        const McpServer* const server = Server();
        if (server != nullptr && server->IsRunning()) {
            return {true, server->GetPort()};
        }
#endif
        return {};
    }

    void McpConnectPanelModel::OnOpenChanged(bool open) {
        if (open) {
            _forcePoll = true;
        }
    }

    void McpConnectPanelModel::Update() {
        SyncStatus(Status());
        SyncAutostart();
        SyncPreview();
        SyncRows();
    }

    void McpConnectPanelModel::SyncStatus(const McpConnectStatus& status) {
        if (_statusShown && status.listening == _view.listening && status.port == _port) {
            return;
        }
        _statusShown = true;
        _view.listening = status.listening;
        _port = status.port;
        _forcePoll = true;
        const StringView text = status.listening ? kStatusListening : kStatusOff;
        _view.statusText.assign(text.data(), text.size());
        _view.addressText = status.listening ? Format("http://127.0.0.1:{}/mcp", status.port) : String();
        _view.canStart = _view.supported && !status.listening;
        _view.canStop = _view.supported && status.listening;
        _view.canCopySetup = _view.supported && status.listening;
    }

    void McpConnectPanelModel::SyncAutostart() {
        IEditorLayoutHost* const host = EditorLayoutHostRegistry::GetInstance().Get();
        EditorSettings* const settings = host != nullptr ? host->GetSettings() : nullptr;
        if (settings == nullptr) {
            return;
        }
        const bool stored = settings->GetPreferences().autostartMcp;
        if (!_autostartLoaded) {
            _autostartLoaded = true;
            _view.autostart = stored;
            _appliedAutostart = stored;
            return;
        }
        if (_view.autostart != _appliedAutostart) {
            EditorPreferences preferences = settings->GetPreferences();
            preferences.autostartMcp = _view.autostart;
            settings->SetPreferences(preferences);
            host->NotifyPreferencesChanged();
            _appliedAutostart = _view.autostart;
            if (settings->SavePreferences()) {
                _view.error.clear();
                _view.hasError = false;
            } else {
                _view.error = Format("Not saved: {}", settings->GetLastSaveError());
                _view.hasError = true;
            }
        } else if (stored != _appliedAutostart) {
            // Another window (the Preferences) changed it: show it and do not write the old value back
            _view.autostart = stored;
            _appliedAutostart = stored;
        }
    }

    void McpConnectPanelModel::SyncPreview() {
        const int32_t last = static_cast<int32_t>(EnumUtils<McpConnectAgent>::Count()) - 1;
        if (_view.agent < 0 || _view.agent > last) {
            _view.agent = _view.agent < 0 ? 0 : last;
        }
        const uint16_t port = _view.listening ? _port : kDefaultMcpPort;
        if (_previewAgent == _view.agent && _previewPort == port) {
            return;
        }
        _previewAgent = _view.agent;
        _previewPort = port;
        _view.setupPreview = MakeMcpConnectSetup(static_cast<McpConnectAgent>(_view.agent), port, kMcpConnectTokenPlaceholder);
    }

    void McpConnectPanelModel::SyncRows() {
        if (!_view.listening) {
            _view.rows.clear();
            _view.hasRows = false;
            return;
        }
        const double now = Now();
        if (!_forcePoll && now < _nextPoll) {
            return;
        }
        _forcePoll = false;
        _nextPoll = now + kPollSeconds;
        PollRows();
    }

    void McpConnectPanelModel::PollRows() {
        Vector<String> names;
        Vector<McpConnectClientStat> stats;
        if (_services.clientNames) {
            names = _services.clientNames();
        }
        if (_services.clientStats) {
            stats = _services.clientStats();
        }
#if BE_WITH_REMOTE_CONTROL
        if (Server() != nullptr && !_services.clientNames && !_services.clientStats) {
            McpServer& server = *Server();
            names = server.GetClientNames();
            const auto now = std::chrono::steady_clock::now();
            for (const McpClientStats& stat : server.GetClientStats()) {
                const auto age = std::chrono::duration_cast<std::chrono::seconds>(now - stat.lastCall);
                stats.push_back({stat.client, stat.calls, stat.errors, stat.lastTool, stat.lastError, static_cast<int64_t>(age.count())});
            }
        }
#endif
        size_t used = 0;
        const auto setRow = [&](StringView name, bool canRevoke) {
            if (used == _view.rows.size()) {
                _view.rows.emplace_back();
            }
            FillRow(_view.rows[used++], name, FindStat(stats, name), canRevoke);
        };
        setRow(kLastingClient, false);
        for (const String& name : names) {
            setRow(name, true);
        }
        _view.rows.resize(used);
        _view.hasRows = used > 0;
    }

    bool McpConnectPanelModel::RunCommand(StringView id, StringView argument) {
        using namespace EditorCommandIds;
        if (id == kMcpConnectStart.View()) {
            ApplicationEvents::StartMcpServerRequestEvent::Emit();
        } else if (id == kMcpConnectStop.View()) {
            ApplicationEvents::StopMcpServerRequestEvent::Emit();
        } else if (id == kMcpConnectCopySetup.View()) {
            CopySetup();
        } else if (id == kMcpConnectRevoke.View()) {
            Revoke(argument);
        } else if (id == kMcpConnectShowCalls.View()) {
            ShowCalls(argument);
        } else {
            return false;
        }
        return true;
    }

    void McpConnectPanelModel::CopySetup() {
        Optional<McpConnectIssued> issued;
        if (_view.canCopySetup) {
            if (_services.issue) {
                issued = _services.issue(kSetupClientPrefix);
            }
#if BE_WITH_REMOTE_CONTROL
            else if (McpServer* const server = Server(); server != nullptr && server->IsRunning()) {
                McpServer::IssuedClient client = server->IssueClient(kSetupClientPrefix);
                issued = McpConnectIssued{std::move(client.name), std::move(client.token), server->GetPort()};
            }
#endif
        }
        if (!issued) {
            EditorToastEvent::Emit(ToastLevel::Warning, kNoServerText);
            return;
        }
        // The token is in this text: it goes to the clipboard and nowhere else, so no toast or log line quotes it
        const McpConnectAgent agent = static_cast<McpConnectAgent>(_view.agent);
        const String text = MakeMcpConnectSetup(agent, issued->port, issued->token);
        const bool copied = _services.copyText ? _services.copyText(text) : CoreManager::GetClipboard().SetText(text);
        if (copied) {
            EditorToastEvent::Emit(ToastLevel::Info, Format("Setup for {} copied: the client is {}", GetMcpConnectAgentLabel(agent), issued->name));
        } else {
            // A token nobody holds would stand until the server stops
            Revoke(issued->name);
            EditorToastEvent::Emit(ToastLevel::Warning, kNotCopiedText);
        }
        _forcePoll = true;
    }

    void McpConnectPanelModel::Revoke(StringView name) {
        if (name == kLastingClient) {
            EditorToastEvent::Emit(ToastLevel::Warning, kLastingRefusal);
            return;
        }
        bool revoked = false;
        if (_services.revoke) {
            revoked = _services.revoke(name);
        }
#if BE_WITH_REMOTE_CONTROL
        else if (McpServer* const server = Server(); server != nullptr) {
            revoked = server->RevokeClient(name);
        }
#endif
        if (!revoked) {
            EditorToastEvent::Emit(ToastLevel::Warning, Format("No client named \"{}\" to revoke", name));
            return;
        }
        _forcePoll = true;
        EditorToastEvent::Emit(ToastLevel::Info, Format("Revoked {}: its token no longer works", name));
    }

    void McpConnectPanelModel::ShowCalls(StringView name) {
        if (name.empty()) {
            return;
        }
        ShowConsoleOnClient(name);
        _slots.RequestConsoleFocus();
    }

}  // namespace BECore
