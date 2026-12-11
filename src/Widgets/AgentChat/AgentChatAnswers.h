#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    // The answers of the `agentchat_*` control methods, written by the generated `WriteJson` (`ControlCall::ReplyObject`): an empty `Optional` writes no
    // member, so a member that is absent never means anything else (src/Widgets/AgentChat/CLAUDE.md, "The contract")

    /// `agentchat_delta`, `agentchat_tool` and `agentchat_done`: `stale` is true when the report is not for the turn in work
    struct AgentChatStaleAnswer {
        BE_CLASS(AgentChatStaleAnswer)

        BE_REFLECT_FIELD bool stale = false;
    };

    /// The message `agentchat_poll` hands the sidecar once
    struct AgentChatRequestAnswer {
        BE_CLASS(AgentChatRequestAnswer)

        BE_REFLECT_FIELD String text;
        BE_REFLECT_FIELD uint32_t turn = 0;
    };

    /// `agentchat_poll`: what the editor wants of the sidecar now; `{}` when nothing
    struct AgentChatPollAnswer {
        BE_CLASS(AgentChatPollAnswer)

        BE_REFLECT_FIELD Optional<uint32_t> cancel;
        BE_REFLECT_FIELD Optional<AgentChatRequestAnswer> request;
        BE_REFLECT_FIELD Optional<bool> reset;
        BE_REFLECT_FIELD Optional<bool> shutdown;
    };

    /// `agentchat_send`: the turn that was queued
    struct AgentChatSentAnswer {
        BE_CLASS(AgentChatSentAnswer)

        BE_REFLECT_FIELD bool serviceConnected = false;
        BE_REFLECT_FIELD uint32_t turn = 0;
    };

    /// A tool call of the assistant's message
    struct AgentChatToolAnswer {
        BE_CLASS(AgentChatToolAnswer)

        BE_REFLECT_FIELD String call;
        BE_REFLECT_FIELD String name;
        BE_REFLECT_FIELD String state;
        BE_REFLECT_FIELD String summary;
    };

    struct AgentChatMessageAnswer {
        BE_CLASS(AgentChatMessageAnswer)

        BE_REFLECT_FIELD String role;
        BE_REFLECT_FIELD String text;
        BE_REFLECT_FIELD Vector<AgentChatToolAnswer> tools;
    };

    struct AgentChatServiceAnswer {
        BE_CLASS(AgentChatServiceAnswer)

        BE_REFLECT_FIELD String backend;
        BE_REFLECT_FIELD bool connected = false;
        BE_REFLECT_FIELD uint64_t polls = 0;
        BE_REFLECT_FIELD String reason;
        BE_REFLECT_FIELD String state;
    };

    /// What the sidecar reported of the turn's cost; a member it did not report is absent
    struct AgentChatUsageAnswer {
        BE_CLASS(AgentChatUsageAnswer)

        BE_REFLECT_FIELD Optional<double> costUsd;
        BE_REFLECT_FIELD Optional<uint64_t> inputTokens;
        BE_REFLECT_FIELD Optional<uint64_t> outputTokens;
    };

    struct AgentChatTurnAnswer {
        BE_CLASS(AgentChatTurnAnswer)

        BE_REFLECT_FIELD String error;
        BE_REFLECT_FIELD uint32_t id = 0;
        BE_REFLECT_FIELD String state;
        BE_REFLECT_FIELD Optional<AgentChatUsageAnswer> usage;
    };

    /// `agentchat_state`: the sidecar as the editor sees it, the turn and the whole transcript
    struct AgentChatStateAnswer {
        BE_CLASS(AgentChatStateAnswer)

        BE_REFLECT_FIELD Vector<AgentChatMessageAnswer> messages;
        BE_REFLECT_FIELD AgentChatServiceAnswer service;
        BE_REFLECT_FIELD AgentChatTurnAnswer turn;
    };

}  // namespace BECore
