#pragma once

#include <BECore/Control/ControlTypes.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <BECore/Utils/Singleton.h>
#include <Widgets/AgentChat/AgentChatAnswers.h>
#include <cstdint>
#include <expected>
#include <utility>

namespace BECore {

    class ControlService;

    CORE_ENUM(AgentChatTurnState, uint8_t, Idle, Queued, Running, Done, Failed, Cancelled)
    CORE_ENUM(AgentChatRole, uint8_t, User, Assistant)
    CORE_ENUM(AgentChatToolState, uint8_t, Running, Done, Failed)
    /// What the sidecar says of itself in a poll (`ready`, `busy`, `not_configured` on the wire)
    CORE_ENUM(AgentChatSidecarState, uint8_t, Ready, Busy, NotConfigured)

    /// One tool call of the assistant's message; @c call is the sidecar's id, the key of its reports
    struct AgentChatToolCall {
        String call;
        String name;
        AgentChatToolState state = AgentChatToolState::Running;
        String summary;
    };

    struct AgentChatMessage {
        AgentChatRole role = AgentChatRole::User;
        uint32_t turn = 0;  // the turn the message belongs to
        String text;
        Vector<AgentChatToolCall> tools;  // the assistant's only
    };

    /// What the sidecar last said about itself in a poll
    struct AgentChatSidecarStatus {
        AgentChatSidecarState state = AgentChatSidecarState::NotConfigured;
        String backend;
        String reason;
    };

    /// What the sidecar reported a turn used; a member it did not report is empty
    struct AgentChatUsage {
        Optional<uint64_t> inputTokens;
        Optional<uint64_t> outputTokens;
        Optional<double> costUsd;

        [[nodiscard]] bool IsEmpty() const {
            return !inputTokens && !outputTokens && !costUsd;
        }
    };

    /// One user message and the reply to it
    struct AgentChatTurn {
        uint32_t id = 0;
        AgentChatTurnState state = AgentChatTurnState::Idle;
        String error;
        bool cancelRequested = false;
        String request;        // the user's text until a poll hands it over
        AgentChatUsage usage;  // from `agentchat_done` of the running turn; the next Send and Clear drop it
    };

    /**
     * @brief The editor's side of the agent chat: the conversation, one turn at a time, and what the sidecar (tools/agentchat/agentchat_bridge.py, a control
     * API client) reports back. No ImGui: the panel draws it.
     *
     * The sidecar pulls (src/Widgets/AgentChat/CLAUDE.md, "The contract"): it calls `agentchat_poll` about four times a second and is handed a message,
     * a cancel or a reset once; it reports with `agentchat_delta`, `agentchat_tool` and `agentchat_done`. An agent inside the editor (AgentChatRunner)
     * takes its place with AttachAgent() and makes the same exchange by typed calls. The session lives as long as the program (the control
     * API cannot drop a handler and the panel is re-created at a switch of the run mode), so the handlers capture the session, never a widget.
     * Main thread only, like the control API.
     */
    class AgentChatSession : public Singleton<AgentChatSession> {
    public:
        /// Seconds without a poll after which the sidecar counts as gone
        static constexpr double kServiceTimeoutSeconds = 3.0;
        /// The transcript keeps this many messages; the oldest are dropped whole
        static constexpr size_t kMaxMessages = 200;
        /// The longest message (the user's, and the assistant's as the deltas add up), in bytes
        static constexpr size_t kMaxMessageBytes = 16 * 1024;
        static constexpr size_t kMaxToolsPerMessage = 64;
        static constexpr size_t kMaxCallBytes = 64;
        static constexpr size_t kMaxNameBytes = 64;
        static constexpr size_t kMaxSummaryBytes = 240;
        static constexpr size_t kMaxReasonBytes = 240;
        static constexpr size_t kMaxErrorBytes = 480;
        /// The name the sidecar's two control connections give in `client_hello`, so the edit history names it as the author of the agent's steps
        static constexpr StringView kClientName = "agentchat";

        using Clock = MoveOnlyFunction<double()>;

        /// @param clock monotonic seconds; the default is the steady clock (a test passes its own). The editor's one session is GetInstance()
        explicit AgentChatSession(Clock clock = {});
        ~AgentChatSession() override;

        /// Registers the methods on @p service (once per service; a second call with the same service does nothing)
        void RegisterControl(ControlService& service);

        /// Queues @p text as the next turn and returns its id. A sidecar that is not connected is not an error: the first poll hands the turn over.
        /// Errors: `agentchat_busy` while a turn is in work, `invalid_params` for an empty or too long text
        std::expected<uint32_t, ControlError> Send(StringView text);
        /// Ends a queued turn at once and asks the sidecar to end a running one; false when no turn is in work
        bool Stop();
        /// Forgets the conversation and tells the sidecar to forget its own; false (nothing changed) while a turn is in work
        bool Clear();
        /// The next poll answers `shutdown` (the sidecar exits, a running turn fails and the sidecar counts as gone)
        void RequestSidecarStop();

        /// An agent inside the editor takes the sidecar's place, or changes what it says about itself: it counts as connected with no poll until
        /// DetachAgent(), and a sidecar that polls meanwhile is handed nothing
        void AttachAgent(AgentChatSidecarStatus status);
        /// The agent is gone: a running turn fails, a queued one waits for the next agent
        void DetachAgent();

        /// What the agent has to do now: the queued message (the turn is Running from here) and a reset once, the cancel as long as it stands
        [[nodiscard]] AgentChatPollAnswer TakeWork();

        // The reports of the running turn. False for a stale one (another turn, or one that ended), which changes nothing. Client text is cut as the
        // control methods of the same job cut it
        bool AppendDelta(uint32_t turn, StringView text);
        /// The row of @p call; without a @p summary it keeps the one it has
        bool ReportTool(uint32_t turn, StringView call, StringView name, AgentChatToolState state, Optional<StringView> summary);
        /// Ends the turn with @p end (Done, Failed or Cancelled); @p error is kept with Failed
        bool FinishTurn(uint32_t turn, AgentChatTurnState end, StringView error, const AgentChatUsage& usage);

        /// Fails a running turn when the sidecar has been silent too long; every method of the session does this first, the panel's frame calls it too
        void Refresh();

        /// True once per session, to the first caller: the editor's start-up connect of the agent is the product's one chance, so a new panel model (a
        /// switch of the run mode) or a Disconnect is never answered by another
        [[nodiscard]] bool TakeAutoConnect() {
            return !std::exchange(_autoConnectTaken, true);
        }

        [[nodiscard]] bool IsServiceConnected() const;
        [[nodiscard]] bool IsTurnInWork() const {
            return _turn.state == AgentChatTurnState::Queued || _turn.state == AgentChatTurnState::Running;
        }
        [[nodiscard]] const AgentChatTurn& GetTurn() const {
            return _turn;
        }
        [[nodiscard]] const Vector<AgentChatMessage>& GetMessages() const {
            return _messages;
        }
        [[nodiscard]] const AgentChatSidecarStatus& GetSidecar() const {
            return _sidecar;
        }
        [[nodiscard]] uint64_t GetPollCount() const {
            return _pollCount;
        }
        /// Grows on every change the panel shows (a message, a delta, a tool, the end of a turn, a poll that changed the status)
        [[nodiscard]] uint64_t GetVersion() const {
            return _version;
        }

    private:
        template <auto Method>
        void Register(ControlService& service, StringView name);

        std::expected<AgentChatPollAnswer, ControlError> HandlePoll(JsonView params);
        std::expected<AgentChatStaleAnswer, ControlError> HandleDelta(JsonView params);
        std::expected<AgentChatStaleAnswer, ControlError> HandleTool(JsonView params);
        std::expected<AgentChatStaleAnswer, ControlError> HandleDone(JsonView params);
        std::expected<AgentChatSentAnswer, ControlError> HandleSend(JsonView params);

        [[nodiscard]] AgentChatStateAnswer BuildState() const;
        /// The assistant's message of the current turn, made at its first delta or tool
        AgentChatMessage& AssistantMessageOfTurn();
        void PushMessage(AgentChatMessage message);
        void EndTurn(AgentChatTurnState state, String error);
        /// True when @p turn is the turn the sidecar is running; any other report is stale
        [[nodiscard]] bool IsRunningTurn(uint32_t turn) const;

        Clock _clock;
        ControlService* _registeredOn = nullptr;

        AgentChatSidecarStatus _sidecar;
        double _lastPollSeconds = -1.0;
        uint64_t _pollCount = 0;
        bool _resetPending = false;
        bool _stopSidecar = false;
        bool _agentAttached = false;
        bool _autoConnectTaken = false;

        AgentChatTurn _turn;
        uint32_t _lastTurnId = 0;  // never reused, also across Clear: a late report of an old turn stays stale
        Vector<AgentChatMessage> _messages;
        uint64_t _version = 0;
    };

}  // namespace BECore
