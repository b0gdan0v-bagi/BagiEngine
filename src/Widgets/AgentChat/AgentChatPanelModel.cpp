#include "AgentChatPanelModel.h"

#include <BECore/Control/ControlService.h>
#include <BECore/GameManager/CoreManager.h>
#include <Generated/AgentChatPanelModel.gen.hpp>
#include <Widgets/AgentChat/AgentChatSession.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/Feedback/ToastEvents.h>

namespace BECore {

    namespace {

        constexpr StringView kNotConnectedText = "Agent not connected";
        constexpr StringView kReadyText = "Agent ready";
        constexpr StringView kBusyText = "Agent busy";
        constexpr StringView kNotConfiguredText = "Agent not configured";

        /// A message of spaces and line breaks only is no message
        bool HasText(const String& text) {
            for (const char c : text) {
                if (c != ' ' && c != '\t' && c != '\n' && c != '\r') {
                    return true;
                }
            }
            return false;
        }

        AgentChatServiceLine LineOf(const AgentChatSession& session) {
            if (!session.IsServiceConnected()) {
                return AgentChatServiceLine::NotConnected;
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

    }  // namespace

    TypedRef AgentChatPanelModel::GetObject() {
        return TypedRef::Of(_view);
    }

    void AgentChatPanelModel::SetServices(AgentChatPanelServices services) {
        _services = services;
        _seen = false;
    }

    AgentChatSession& AgentChatPanelModel::GetSession() const {
        return _services.session != nullptr ? *_services.session : AgentChatSession::GetInstance();
    }

    void AgentChatPanelModel::Initialize() {
        GetSession().RegisterControl(_services.control != nullptr ? *_services.control : CoreManager::GetControlService());
        _slots.Register();
        Update();
    }

    void AgentChatPanelModel::Update() {
        AgentChatSession& session = GetSession();
        session.Refresh();
        const AgentChatServiceLine line = LineOf(session);
        if (!_seen || session.GetVersion() != _lastVersion || line != _view.serviceLine) {
            _view.serviceLine = line;
            SetServiceText(_view.serviceText, line, session.GetSidecar());
            _view.version = session.GetVersion();
            _lastVersion = session.GetVersion();
            _seen = true;
        }
        const bool inWork = session.IsTurnInWork();
        _view.hasMessages = !session.GetMessages().empty();
        _view.queued = session.GetTurn().state == AgentChatTurnState::Queued;
        _view.canSend = !inWork && HasText(_view.input);
        _view.canStop = inWork;
        _view.canClear = !inWork && _view.hasMessages;
    }

    void AgentChatPanelModel::ShowError(StringView text) const {
        EditorToastEvent::Emit(ToastLevel::Warning, text);
    }

    void AgentChatPanelModel::SendTyped() {
        if (!HasText(_view.input)) {
            return;
        }
        const std::expected<uint32_t, ControlError> sent = GetSession().Send(StringView(_view.input.data(), _view.input.size()));
        if (!sent) {
            ShowError(StringView(sent.error().message.data(), sent.error().message.size()));
            return;
        }
        _view.input.clear();
    }

    bool AgentChatPanelModel::RunCommand(StringView id, StringView /*argument*/) {
        const PoolString send = EditorCommandIds::kAgentChatSend;
        const PoolString stop = EditorCommandIds::kAgentChatStop;
        const PoolString clear = EditorCommandIds::kAgentChatClear;
        if (id == send.ToStringView()) {
            SendTyped();
        } else if (id == stop.ToStringView()) {
            GetSession().Stop();
        } else if (id == clear.ToStringView()) {
            if (!GetSession().Clear()) {
                ShowError("Stop the turn in work before clearing the conversation");
            }
        } else {
            return false;
        }
        Update();
        return true;
    }

}  // namespace BECore
