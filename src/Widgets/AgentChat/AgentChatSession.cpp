#include "AgentChatSession.h"

#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/Text/Utf8.h>
#include <BECore/Time/FrameWake.h>
#include <chrono>

namespace BECore {

    namespace {

        constexpr StringView kBusyCode = "agentchat_busy";
        constexpr StringView kNoTurnCode = "agentchat_no_turn";

        constexpr StringView kSidecarGoneError = "the sidecar went away";
        constexpr StringView kSidecarStoppedError = "the sidecar was stopped";
        constexpr StringView kSidecarRestartedError = "the sidecar restarted";
        constexpr StringView kAgentStoppedError = "the agent was stopped";

        constexpr char32_t kLastC0Control = 0x1F;
        constexpr char32_t kDelete = 0x7F;
        constexpr char32_t kLastC1Control = 0x9F;

        double SteadySeconds() {
            const auto now = std::chrono::steady_clock::now().time_since_epoch();
            return std::chrono::duration<double>(now).count();
        }

        ControlError InvalidParams(StringView message) {
            return ControlError{String(ControlErrors::kInvalidParams), String(message)};
        }

        bool IsControlCharacter(char32_t codePoint) {
            return codePoint <= kLastC0Control || (codePoint >= kDelete && codePoint <= kLastC1Control);
        }

        /// @p text as it may be kept: cut after at most @p maxBytes bytes between two characters, malformed bytes made U+FFFD and control characters left out.
        /// A line break and a tab stay in @p multiLine text and are a space in a one-line one
        String CutClientText(StringView text, size_t maxBytes, bool multiLine) {
            String out;
            size_t pos = 0;
            while (pos < text.size()) {
                char32_t codePoint = Utf8::DecodeNext(text, pos);
                if (codePoint == U'\n' || codePoint == U'\t') {
                    codePoint = multiLine ? codePoint : U' ';
                } else if (IsControlCharacter(codePoint)) {
                    continue;
                }
                const size_t before = out.size();
                Utf8::Append(out, codePoint);
                if (out.size() > maxBytes) {
                    out.resize(before);
                    break;
                }
            }
            return out;
        }

        String OneLine(JsonView params, StringView key, size_t maxBytes) {
            const Optional<String> value = GetParamString(params, key);
            return value ? CutClientText(StringView(*value), maxBytes, false) : String();
        }

        StringView WireName(AgentChatToolState state) {
            switch (state) {
                case AgentChatToolState::Running:
                    return "running";
                case AgentChatToolState::Done:
                    return "done";
                case AgentChatToolState::Failed:
                    return "failed";
            }
            return "failed";
        }

        StringView WireName(AgentChatSidecarState state) {
            switch (state) {
                case AgentChatSidecarState::Ready:
                    return "ready";
                case AgentChatSidecarState::Busy:
                    return "busy";
                case AgentChatSidecarState::NotConfigured:
                    return "not_configured";
            }
            return "not_configured";
        }

        StringView WireName(AgentChatRole role) {
            return role == AgentChatRole::User ? "user" : "assistant";
        }

        Optional<AgentChatToolState> ToolStateOf(StringView name) {
            for (const AgentChatToolState state : {AgentChatToolState::Running, AgentChatToolState::Done, AgentChatToolState::Failed}) {
                if (WireName(state) == name) {
                    return state;
                }
            }
            return {};
        }

        Optional<AgentChatSidecarState> SidecarStateOf(StringView name) {
            for (const AgentChatSidecarState state : {AgentChatSidecarState::Ready, AgentChatSidecarState::Busy, AgentChatSidecarState::NotConfigured}) {
                if (WireName(state) == name) {
                    return state;
                }
            }
            return {};
        }

        /// The turn a report names; none for a missing, mistyped or non-positive one. One past the ids there are is 0, which no turn has
        Optional<uint32_t> TurnOf(JsonView params) {
            const Optional<int64_t> turn = GetParamInt(params, "turn");
            if (!turn || *turn <= 0) {
                return {};
            }
            return *turn > std::numeric_limits<uint32_t>::max() ? 0u : static_cast<uint32_t>(*turn);
        }

        /// A member of `usage` that is a count: none when absent, an error when it is not an integer of 0 or more
        std::expected<Optional<uint64_t>, ControlError> ReadUsageCount(JsonView usage, StringView key) {
            if (!FindParam(usage, key)) {
                return Optional<uint64_t>();
            }
            const Optional<int64_t> value = GetParamInt(usage, key);
            if (!value || *value < 0) {
                return std::unexpected(InvalidParams("'usage' counts must be integers of 0 or more"));
            }
            return Optional<uint64_t>(static_cast<uint64_t>(*value));
        }

        /// The `usage` of `agentchat_done`: empty when absent; an error when it is not an object or a member has the wrong type or is negative. An unknown
        /// member is ignored
        std::expected<AgentChatUsage, ControlError> ReadUsage(JsonView params) {
            AgentChatUsage usage;
            const Optional<JsonView> member = FindParam(params, "usage");
            if (!member) {
                return usage;
            }
            if (!member->IsObject()) {
                return std::unexpected(InvalidParams("'usage' must be an object"));
            }
            const auto input = ReadUsageCount(*member, "inputTokens");
            const auto output = ReadUsageCount(*member, "outputTokens");
            if (!input || !output) {
                return std::unexpected(!input ? input.error() : output.error());
            }
            usage.inputTokens = *input;
            usage.outputTokens = *output;
            if (FindParam(*member, "costUsd")) {
                usage.costUsd = GetParamNumber(*member, "costUsd");
                if (!usage.costUsd || *usage.costUsd < 0.0) {
                    return std::unexpected(InvalidParams("'usage.costUsd' must be a number of 0 or more"));
                }
            }
            return usage;
        }

    }  // namespace

    AgentChatSession::AgentChatSession(Clock clock) : _clock(clock ? std::move(clock) : Clock(&SteadySeconds)) {}

    AgentChatSession::~AgentChatSession() = default;

    template <auto Method>
    void AgentChatSession::Register(ControlService& service, StringView name) {
        service.RegisterHandler(name, [this](ControlCall& call) {
            auto result = (this->*Method)(call.Params());
            if (result) {
                call.ReplyObject(*result);
            } else {
                call.Fail(result.error());
            }
        });
    }

    void AgentChatSession::RegisterControl(ControlService& service) {
        if (_registeredOn == &service) {
            return;
        }
        _registeredOn = &service;
        Register<&AgentChatSession::HandlePoll>(service, "agentchat_poll");
        Register<&AgentChatSession::HandleDelta>(service, "agentchat_delta");
        Register<&AgentChatSession::HandleTool>(service, "agentchat_tool");
        Register<&AgentChatSession::HandleDone>(service, "agentchat_done");
        Register<&AgentChatSession::HandleSend>(service, "agentchat_send");
        service.RegisterHandler("agentchat_stop", [this](ControlCall& call) {
            if (Stop()) {
                call.ReplyEmpty();
            } else {
                call.Fail(kNoTurnCode, "no turn is in work");
            }
        });
        service.RegisterHandler("agentchat_clear", [this](ControlCall& call) {
            if (Clear()) {
                call.ReplyEmpty();
            } else {
                call.Fail(kBusyCode, "a turn is in work: stop it first");
            }
        });
        service.RegisterHandler("agentchat_state", [this](ControlCall& call) {
            Refresh();
            call.ReplyObject(BuildState());
        });

        service.DescribeMethod(
            "agentchat_poll",
            ControlMethodInfo{"Called by the agent chat sidecar: its status in, a message to answer, a cancel, a reset or a shutdown out",
                              {ControlParamInfo{"state", "string", false, "ready (default), busy or not_configured"},
                               ControlParamInfo{"backend", "string", false, "the name of the backend the sidecar runs"}, ControlParamInfo{"reason", "string", false, "why it is not configured"},
                               ControlParamInfo{"turn", "integer", false, "the turn the sidecar runs now, 0 for none; the turn the editor shows as running fails when it differs"}},
                              /*quiet=*/true});
        service.DescribeMethod("agentchat_delta",
                               ControlMethodInfo{"Called by the sidecar: a piece of the assistant's reply to the turn in work",
                                                 {ControlParamInfo{"turn", "integer", true, "the turn of the request"}, ControlParamInfo{"text", "string", true, "the piece, appended to the reply"}},
                                                 /*quiet=*/true});
        service.DescribeMethod("agentchat_tool",
                               ControlMethodInfo{"Called by the sidecar: a tool call of the turn in work started, ended or failed",
                                                 {ControlParamInfo{"turn", "integer", true, "the turn of the request"}, ControlParamInfo{"call", "string", true, "the id of the call"},
                                                  ControlParamInfo{"name", "string", true, "the tool"}, ControlParamInfo{"state", "string", true, "running, done or failed"},
                                                  ControlParamInfo{"summary", "string", false, "a short line about it"}},
                                                 /*quiet=*/true});
        service.DescribeMethod("agentchat_done",
                               ControlMethodInfo{"Called by the sidecar: the turn in work ended",
                                                 {ControlParamInfo{"turn", "integer", true, "the turn of the request"}, ControlParamInfo{"status", "string", true, "ok, failed or cancelled"},
                                                  ControlParamInfo{"error", "string", false, "with failed: why"}},
                                                 /*quiet=*/true});
        service.DescribeMethod("agentchat_send",
                               ControlMethodInfo{"Sends a message to the agent chat (the panel's Send); one turn at a time", {ControlParamInfo{"text", "string", true, "1 to 16384 bytes"}}});
        service.DescribeMethod("agentchat_stop", ControlMethodInfo{"Stops the turn in work of the agent chat", {}});
        service.DescribeMethod("agentchat_clear", ControlMethodInfo{"Forgets the conversation of the agent chat; refused while a turn is in work", {}});
        service.DescribeMethod("agentchat_state", ControlMethodInfo{"The agent chat sidecar as the editor sees it, the turn and the whole transcript", {}, /*quiet=*/true});
    }

    bool AgentChatSession::IsServiceConnected() const {
        if (_agentAttached) {
            return true;
        }
        return _lastPollSeconds >= 0.0 && _clock() - _lastPollSeconds <= kServiceTimeoutSeconds;
    }

    void AgentChatSession::Refresh() {
        if (_turn.state == AgentChatTurnState::Running && !IsServiceConnected()) {
            EndTurn(AgentChatTurnState::Failed, String(kSidecarGoneError));
        }
    }

    void AgentChatSession::EndTurn(AgentChatTurnState state, String error) {
        _turn.state = state;
        _turn.error = std::move(error);
        _turn.cancelRequested = false;
        _turn.request.clear();
        // A tool the sidecar never closed would show as running for ever
        if (!_messages.empty() && _messages.back().role == AgentChatRole::Assistant && _messages.back().turn == _turn.id) {
            for (AgentChatToolCall& tool : _messages.back().tools) {
                if (tool.state == AgentChatToolState::Running) {
                    tool.state = AgentChatToolState::Failed;
                }
            }
        }
        ++_version;
    }

    void AgentChatSession::PushMessage(AgentChatMessage message) {
        _messages.push_back(std::move(message));
        if (_messages.size() > kMaxMessages) {
            _messages.erase(_messages.begin(), _messages.begin() + static_cast<ptrdiff_t>(_messages.size() - kMaxMessages));
        }
    }

    AgentChatMessage& AgentChatSession::AssistantMessageOfTurn() {
        if (_messages.empty() || _messages.back().role != AgentChatRole::Assistant || _messages.back().turn != _turn.id) {
            AgentChatMessage message;
            message.role = AgentChatRole::Assistant;
            message.turn = _turn.id;
            PushMessage(std::move(message));
        }
        return _messages.back();
    }

    bool AgentChatSession::IsRunningTurn(uint32_t turn) const {
        return _turn.state == AgentChatTurnState::Running && _turn.id == turn;
    }

    std::expected<uint32_t, ControlError> AgentChatSession::Send(StringView text) {
        Refresh();
        if (text.empty() || text.size() > kMaxMessageBytes) {
            return std::unexpected(InvalidParams("'text' must be 1 to 16384 bytes"));
        }
        String kept = CutClientText(text, kMaxMessageBytes, true);
        if (kept.empty()) {
            return std::unexpected(InvalidParams("'text' has nothing to send"));
        }
        if (IsTurnInWork()) {
            return std::unexpected(ControlError{String(kBusyCode), String("a turn is in work: wait for it or stop it")});
        }
        _turn = AgentChatTurn{};
        _turn.id = ++_lastTurnId;
        _turn.state = AgentChatTurnState::Queued;
        _turn.request = kept;
        AgentChatMessage message;
        message.role = AgentChatRole::User;
        message.turn = _turn.id;
        message.text = std::move(kept);
        PushMessage(std::move(message));
        ++_version;
        // An agent inside the editor looks for work between frames, so one has to run
        WakeMainLoop();
        return _turn.id;
    }

    bool AgentChatSession::Stop() {
        Refresh();
        WakeMainLoop();
        if (_turn.state == AgentChatTurnState::Queued) {
            EndTurn(AgentChatTurnState::Cancelled, {});
            return true;
        }
        if (_turn.state == AgentChatTurnState::Running) {
            if (!_turn.cancelRequested) {
                _turn.cancelRequested = true;
                ++_version;
            }
            return true;
        }
        return false;
    }

    bool AgentChatSession::Clear() {
        Refresh();
        if (IsTurnInWork()) {
            return false;
        }
        _messages.clear();
        _turn = AgentChatTurn{};
        _resetPending = true;
        ++_version;
        WakeMainLoop();
        return true;
    }

    void AgentChatSession::RequestSidecarStop() {
        _stopSidecar = true;
    }

    void AgentChatSession::AttachAgent(AgentChatSidecarStatus status) {
        const bool changed = !_agentAttached || status.state != _sidecar.state || status.backend != _sidecar.backend || status.reason != _sidecar.reason;
        _agentAttached = true;
        _sidecar = std::move(status);
        // Asked of a sidecar that is not there: it must not stop the next one
        _stopSidecar = false;
        if (changed) {
            ++_version;
        }
    }

    void AgentChatSession::DetachAgent() {
        if (!_agentAttached) {
            return;
        }
        _agentAttached = false;
        _lastPollSeconds = -1.0;
        if (_turn.state == AgentChatTurnState::Running) {
            EndTurn(AgentChatTurnState::Failed, String(kAgentStoppedError));
        }
        ++_version;
    }

    AgentChatPollAnswer AgentChatSession::TakeWork() {
        AgentChatPollAnswer work;
        if (std::exchange(_resetPending, false)) {
            work.reset = true;
        }
        if (_turn.state == AgentChatTurnState::Queued) {
            _turn.state = AgentChatTurnState::Running;
            AgentChatRequestAnswer& request = work.request.emplace();
            request.turn = _turn.id;
            request.text = std::move(_turn.request);
            _turn.request.clear();
            ++_version;
        } else if (_turn.state == AgentChatTurnState::Running && _turn.cancelRequested) {
            work.cancel = _turn.id;
        }
        return work;
    }

    bool AgentChatSession::AppendDelta(uint32_t turn, StringView text) {
        Refresh();
        if (!IsRunningTurn(turn)) {
            return false;
        }
        AgentChatMessage& message = AssistantMessageOfTurn();
        if (message.text.size() < kMaxMessageBytes) {
            message.text += CutClientText(text, kMaxMessageBytes - message.text.size(), true);
            ++_version;
        }
        return true;
    }

    bool AgentChatSession::ReportTool(uint32_t turn, StringView call, StringView name, AgentChatToolState state, Optional<StringView> summary) {
        Refresh();
        if (!IsRunningTurn(turn)) {
            return false;
        }
        const String keptCall = CutClientText(call, kMaxCallBytes, false);
        AgentChatMessage& message = AssistantMessageOfTurn();
        AgentChatToolCall* tool = nullptr;
        for (AgentChatToolCall& existing : message.tools) {
            if (existing.call == keptCall) {
                tool = &existing;
                break;
            }
        }
        if (tool == nullptr) {
            if (message.tools.size() >= kMaxToolsPerMessage) {
                return true;
            }
            tool = &message.tools.emplace_back();
            tool->call = keptCall;
            tool->name = CutClientText(name, kMaxNameBytes, false);
        }
        tool->state = state;
        if (summary) {
            tool->summary = CutClientText(*summary, kMaxSummaryBytes, false);
        }
        ++_version;
        return true;
    }

    bool AgentChatSession::FinishTurn(uint32_t turn, AgentChatTurnState end, StringView error, const AgentChatUsage& usage) {
        Refresh();
        if (!IsRunningTurn(turn)) {
            return false;
        }
        _turn.usage = usage;
        EndTurn(end, end == AgentChatTurnState::Failed ? CutClientText(error, kMaxErrorBytes, false) : String());
        return true;
    }

    std::expected<AgentChatPollAnswer, ControlError> AgentChatSession::HandlePoll(JsonView params) {
        if (!params.IsObject()) {
            return std::unexpected(InvalidParams("params must be an object"));
        }
        AgentChatSidecarStatus status;
        const Optional<String> stateName = GetParamString(params, "state");
        if (stateName) {
            const Optional<AgentChatSidecarState> state = SidecarStateOf(StringView(*stateName));
            if (!state) {
                return std::unexpected(InvalidParams("'state' must be ready, busy or not_configured"));
            }
            status.state = *state;
        } else {
            status.state = AgentChatSidecarState::Ready;
        }
        status.backend = OneLine(params, "backend", kMaxNameBytes);
        status.reason = OneLine(params, "reason", kMaxReasonBytes);
        // The turn the sidecar runs, 0 for none. A sidecar that does not say (the key is absent) is not checked, so an older one still works
        Optional<int64_t> sidecarTurn;
        if (FindParam(params, "turn")) {
            sidecarTurn = GetParamInt(params, "turn");
            if (!sidecarTurn || *sidecarTurn < 0) {
                return std::unexpected(InvalidParams("'turn' must be 0 or the id of the turn the sidecar runs"));
            }
        }

        if (_agentAttached) {
            return AgentChatPollAnswer{};
        }

        // A sidecar that comes back after the timeout finds the turn it dropped already failed
        Refresh();
        const bool wasConnected = IsServiceConnected();
        const bool changed = status.state != _sidecar.state || status.backend != _sidecar.backend || status.reason != _sidecar.reason;
        _sidecar = std::move(status);
        _lastPollSeconds = _clock();
        ++_pollCount;
        if (changed || !wasConnected) {
            ++_version;
        }

        AgentChatPollAnswer answer;
        // Said before a request is handed over: the turn this poll starts is never the one that fails. A sidecar started again within the silence timeout runs
        // nothing of the turn the editor shows as running
        if (sidecarTurn && _turn.state == AgentChatTurnState::Running && static_cast<int64_t>(_turn.id) != *sidecarTurn) {
            EndTurn(AgentChatTurnState::Failed, String(kSidecarRestartedError));
        }
        if (std::exchange(_stopSidecar, false)) {
            // The sidecar exits on this answer and reports nothing more
            if (_turn.state == AgentChatTurnState::Running) {
                EndTurn(AgentChatTurnState::Failed, String(kSidecarStoppedError));
            }
            _lastPollSeconds = -1.0;
            ++_version;
            answer.shutdown = true;
            return answer;
        }
        return TakeWork();
    }

    std::expected<AgentChatStaleAnswer, ControlError> AgentChatSession::HandleDelta(JsonView params) {
        if (!params.IsObject()) {
            return std::unexpected(InvalidParams("params must be an object"));
        }
        const Optional<uint32_t> turn = TurnOf(params);
        const Optional<String> text = GetParamString(params, "text");
        if (!turn || !text) {
            return std::unexpected(InvalidParams("'turn' (positive integer) and 'text' (string) are required"));
        }
        AgentChatStaleAnswer answer;
        answer.stale = !AppendDelta(*turn, StringView(*text));
        return answer;
    }

    std::expected<AgentChatStaleAnswer, ControlError> AgentChatSession::HandleTool(JsonView params) {
        if (!params.IsObject()) {
            return std::unexpected(InvalidParams("params must be an object"));
        }
        const Optional<uint32_t> turn = TurnOf(params);
        if (!turn) {
            return std::unexpected(InvalidParams("'turn' (positive integer) is required"));
        }
        const Optional<String> stateName = GetParamString(params, "state");
        const Optional<AgentChatToolState> state = stateName ? ToolStateOf(StringView(*stateName)) : Optional<AgentChatToolState>();
        if (!state) {
            return std::unexpected(InvalidParams("'state' must be running, done or failed"));
        }
        const String call = OneLine(params, "call", kMaxCallBytes);
        const String name = OneLine(params, "name", kMaxNameBytes);
        if (call.empty() || name.empty()) {
            return std::unexpected(InvalidParams("'call' and 'name' (strings) are required"));
        }
        // Present but empty clears the row's summary, absent keeps it
        const Optional<String> summary = GetParamString(params, "summary");
        AgentChatStaleAnswer answer;
        answer.stale = !ReportTool(*turn, StringView(call), StringView(name), *state, summary ? Optional<StringView>(StringView(*summary)) : Optional<StringView>());
        return answer;
    }

    std::expected<AgentChatStaleAnswer, ControlError> AgentChatSession::HandleDone(JsonView params) {
        if (!params.IsObject()) {
            return std::unexpected(InvalidParams("params must be an object"));
        }
        const Optional<uint32_t> turn = TurnOf(params);
        if (!turn) {
            return std::unexpected(InvalidParams("'turn' (positive integer) is required"));
        }
        const Optional<String> status = GetParamString(params, "status");
        AgentChatTurnState end = AgentChatTurnState::Idle;
        if (status && *status == "ok") {
            end = AgentChatTurnState::Done;
        } else if (status && *status == "failed") {
            end = AgentChatTurnState::Failed;
        } else if (status && *status == "cancelled") {
            end = AgentChatTurnState::Cancelled;
        } else {
            return std::unexpected(InvalidParams("'status' must be ok, failed or cancelled"));
        }
        const std::expected<AgentChatUsage, ControlError> usage = ReadUsage(params);
        if (!usage) {
            return std::unexpected(usage.error());
        }
        const Optional<String> error = GetParamString(params, "error");
        AgentChatStaleAnswer answer;
        answer.stale = !FinishTurn(*turn, end, error ? StringView(*error) : StringView(), *usage);
        return answer;
    }

    std::expected<AgentChatSentAnswer, ControlError> AgentChatSession::HandleSend(JsonView params) {
        const Optional<String> text = params.IsObject() ? GetParamString(params, "text") : Optional<String>();
        if (!text) {
            return std::unexpected(InvalidParams("'text' (string) is required"));
        }
        const std::expected<uint32_t, ControlError> turn = Send(StringView(*text));
        if (!turn) {
            return std::unexpected(turn.error());
        }
        AgentChatSentAnswer answer;
        answer.turn = *turn;
        answer.serviceConnected = IsServiceConnected();
        return answer;
    }

    AgentChatStateAnswer AgentChatSession::BuildState() const {
        AgentChatStateAnswer state;
        state.service.backend = _sidecar.backend;
        state.service.connected = IsServiceConnected();
        state.service.polls = _pollCount;
        state.service.reason = _sidecar.reason;
        state.service.state = String(WireName(_sidecar.state));
        state.turn.id = _turn.id;
        state.turn.state = String(EnumUtils<AgentChatTurnState>::ToString(_turn.state));
        state.turn.error = _turn.error;
        if (!_turn.usage.IsEmpty()) {
            AgentChatUsageAnswer& usage = state.turn.usage.emplace();
            usage.inputTokens = _turn.usage.inputTokens;
            usage.outputTokens = _turn.usage.outputTokens;
            usage.costUsd = _turn.usage.costUsd;
        }
        for (const AgentChatMessage& message : _messages) {
            AgentChatMessageAnswer item;
            item.role = String(WireName(message.role));
            item.text = message.text;
            for (const AgentChatToolCall& tool : message.tools) {
                AgentChatToolAnswer toolItem;
                toolItem.call = tool.call;
                toolItem.name = tool.name;
                toolItem.state = String(WireName(tool.state));
                toolItem.summary = tool.summary;
                item.tools.push_back(std::move(toolItem));
            }
            state.messages.push_back(std::move(item));
        }
        return state;
    }

}  // namespace BECore
