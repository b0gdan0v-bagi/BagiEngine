#pragma once

#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstdint>
#include <expected>

namespace BECore {

    /// The settings of the chat's agent, in the editor's user folder
    inline constexpr StringView kAgentChatSettingsFile = "agent.json";

    /// Who answers the chat: the person's `claude` run by the editor, or the Python sidecar (tools/agentchat)
    CORE_ENUM(AgentChatAgentKind, uint8_t, Claude, Sidecar)

    struct AgentChatSettings {
        AgentChatAgentKind agent = AgentChatAgentKind::Claude;
        /// The program of `Claude` and the arguments in front of ours
        Vector<String> command{String("claude")};
        /// Empty: the program's default
        String model;
        Optional<double> maxBudgetUsd;
    };

    /**
     * @brief Reads the text of `agent.json`: `agent` (`claude`, `sidecar`), `command` (a program or a list of arguments, never split by a shell),
     * `model`, `maxBudgetUsd`, each optional; an unknown key is ignored. The error names the key and never holds its value
     */
    [[nodiscard]] std::expected<AgentChatSettings, String> ParseAgentChatSettings(StringView text);

    /// The settings of @p file; the defaults when there is no such file (or @p file is empty)
    [[nodiscard]] std::expected<AgentChatSettings, String> LoadAgentChatSettings(const Path& file);

}  // namespace BECore
