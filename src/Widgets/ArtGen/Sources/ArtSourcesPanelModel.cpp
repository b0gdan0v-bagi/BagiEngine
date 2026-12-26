#include "ArtSourcesPanelModel.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Time/FrameDemand.h>
#include <Generated/ArtSourcesPanelModel.gen.hpp>
#include <Widgets/ArtGen/ArtGenPanelModel.h>
#include <Widgets/ArtGen/Inbox/ArtInboxServer.h>
#include <Widgets/EditorLayout/EditorCommands.h>

namespace BECore {

    namespace {

        constexpr StringView kNotKnown = "-";

        StringView StateWords(StringView state) {
            if (state == "not_connected") {
                return "not connected";
            }
            if (state == "not_running") {
                return "not running";
            }
            if (state == "not_installed") {
                return "not installed";
            }
            if (state == "signed_out") {
                return "signed out";
            }
            if (state == "no_orders") {
                return "takes no orders";
            }
            if (state == "web") {
                return "on its page";
            }
            return ArtGenStateWords(state);
        }

        StringView StyleOf(StringView state) {
            if (state == kGeneratorReady) {
                return "Success";
            }
            return state == "web" || state == "unavailable" ? "Disabled" : "Warning";
        }

        String KindWords(const Vector<String>& kinds) {
            String words;
            for (const String& kind : kinds) {
                if (!words.empty()) {
                    words += ", ";
                }
                const StringView name(kind);
                const StringView word = name == kKindImage ? "pictures" : name == kKindAudio ? "sounds" : name == kKindModel ? "models" : name;
                words.append(word.data(), word.size());
            }
            return words.empty() ? String(kNotKnown) : words;
        }

    }  // namespace

    ArtGenSession& ArtSourcesPanelModel::GetSession() const {
        return _session != nullptr ? *_session : ArtGenSession::GetInstance();
    }

    TypedRef ArtSourcesPanelModel::GetObject() {
        return TypedRef::Of(_view);
    }

    void ArtSourcesPanelModel::OnOpenChanged(bool open) {
        if (open) {
            _askedAt.reset();
            _stale = true;
        }
    }

    void ArtSourcesPanelModel::Ask() {
        _askedAt = std::chrono::steady_clock::now();
        GetSession().AskSources();
    }

    void ArtSourcesPanelModel::KeepFresh() {
        if (GetSession().GetGpuAddress().empty()) {
            _askedAt.reset();
            return;
        }
        const auto interval = std::chrono::duration_cast<std::chrono::steady_clock::duration>(std::chrono::duration<double>(ArtGenPanelModel::kGpuStatusSeconds));
        if (!_askedAt || std::chrono::steady_clock::now() - *_askedAt >= interval) {
            Ask();
        }
        CoreManager::GetFrameDemand().WakeAt(*_askedAt + interval);
    }

    void ArtSourcesPanelModel::Update() {
        KeepFresh();
        const ArtGenSession& session = GetSession();
        const ArtInboxServer* server = session.GetArtInboxServer();
        const uint32_t serverVersion = server != nullptr ? server->GetVersion() : 0;
        // The service goes away by silence, which moves no version
        const bool connected = session.IsServiceConnected();
        if (_stale || _sessionVersion != session.Version() || _serverVersion != serverVersion || _connected != connected) {
            _stale = false;
            _sessionVersion = session.Version();
            _serverVersion = serverVersion;
            _connected = connected;
            Refresh();
        }
    }

    void ArtSourcesPanelModel::Refresh() {
        const ArtGenSourcesAnswer answer = GetSession().BuildSources();
        _view.rows.clear();
        _view.warning.clear();
        for (const ArtGenSourceAnswer& source : answer.sources) {
            const bool isDefault = source.id == answer.target;
            ArtSourceRowView& row = _view.rows.emplace_back();
            row.id = source.id;
            row.name = source.title;
            row.state = String(StateWords(StringView(source.state)));
            row.style = String(StyleOf(StringView(source.state)));
            row.reason = source.reason ? *source.reason : String();
            row.kinds = KindWords(source.kinds);
            row.queue = source.queue ? Format("{}", *source.queue) : String(kNotKnown);
            row.mark = isDefault ? "default" : "";
            row.useText = "Use";
            row.canUse = source.canBeDefault && !isDefault;
            if (isDefault && StringView(source.state) != kGeneratorReady) {
                _view.warning = Format("{}, the default, is {}", row.name, row.state);
                if (!row.reason.empty()) {
                    _view.warning += Format(": {}", row.reason);
                }
            }
        }
        _view.hasWarning = !_view.warning.empty();
    }

    bool ArtSourcesPanelModel::RunCommand(StringView id, StringView argument) {
        const auto is = [id](PoolString command) { return id == command.ToStringView(); };
        if (is(EditorCommandIds::kArtSourcesRefresh)) {
            Ask();
            _stale = true;
            return true;
        }
        if (is(EditorCommandIds::kArtSourcesUse)) {
            if (const auto set = GetSession().SetDefaultSource(argument); !set) {
                LOG_WARNING("Art sources: {}", set.error());
            }
            return true;
        }
        return false;
    }

}  // namespace BECore
