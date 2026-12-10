#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <Widgets/AgentChat/AgentChatSlots.h>
#include <Widgets/PanelAssets/IPanelModel.h>
#include <cstdint>

namespace BECore {

    class AgentChatSession;
    class ControlService;

    /// What the service line of the panel says: the sidecar is gone (or never came), or what it reported in its last poll
    CORE_ENUM(AgentChatServiceLine, uint8_t, NotConnected, Ready, Busy, NotConfigured)

    /// What `AgentChatPanel.xml` binds to (the source `chat`)
    struct AgentChatPanelView {
        BE_CLASS(AgentChatPanelView)

        /// The one-line field; the asset writes it at every change and `agentChat.send` empties it
        BE_REFLECT_FIELD String input;
        BE_REFLECT_FIELD bool canSend = false;
        BE_REFLECT_FIELD bool canStop = false;
        BE_REFLECT_FIELD bool canClear = false;
        BE_REFLECT_FIELD bool hasMessages = false;
        /// The message is sent but the sidecar has not taken it yet (not connected, or between two polls)
        BE_REFLECT_FIELD bool queued = false;
        BE_REFLECT_FIELD AgentChatServiceLine serviceLine = AgentChatServiceLine::NotConnected;
        BE_REFLECT_FIELD String serviceText;
        /// The session's version the transcript was last seen at: it moves only when the session's did
        BE_REFLECT_FIELD uint64_t version = 0;
    };

    /// What a test replaces: the session and the control service the model registers the methods on (the editor's own when null). Both must outlive the model
    struct AgentChatPanelServices {
        AgentChatSession* session = nullptr;
        ControlService* control = nullptr;
    };

    /**
     * @brief The model of the Agent Chat panel asset (source `chat`): what its buttons and its input do over the session, and the view they bind.
     *
     * Commands (only while the panel is open): `agentChat.send` sends the typed text and empties the input, `agentChat.stop` stops the turn in work,
     * `agentChat.clear` forgets the conversation. A message with no sidecar connected is queued, not refused (`queued`). The control methods are
     * registered in `Initialize` with the slot `agentChatTranscript` (`AgentChatSlots`), so they exist while the window is closed
     * (src/Widgets/AgentChat/CLAUDE.md, "Lifetime and threads"). The view is made again only when the session's version or the service line moved, so a
     * frame with nothing new allocates nothing.
     */
    class AgentChatPanelModel : public IPanelModel {
        BE_CLASS(AgentChatPanelModel)
    public:
        AgentChatPanelModel() = default;

        [[nodiscard]] TypedRef GetObject() override;
        void Initialize() override;
        void Update() override;
        bool RunCommand(StringView id, StringView argument) override;

        void SetServices(AgentChatPanelServices services);

        [[nodiscard]] const AgentChatPanelView& GetView() const {
            return _view;
        }
        /// The session the panel shows: the editor's own unless a test passed one
        [[nodiscard]] AgentChatSession& GetSession() const;

    private:
        void SendTyped();
        void ShowError(StringView text) const;

        AgentChatPanelView _view;
        AgentChatPanelServices _services;
        AgentChatSlots _slots{*this};
        uint64_t _lastVersion = 0;
        bool _seen = false;  ///< the view was made at least once
    };

}  // namespace BECore
