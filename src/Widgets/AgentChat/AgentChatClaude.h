#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/ChildProcess.h>

namespace BECore {

    class McpTable;

    /// One run of the `claude` program: one message of the chat
    struct AgentChatClaudeRun {
        /// The program and the arguments in front of ours
        Vector<String> command;
        /// A folder of its own with no file of a project in it: the program reads what it finds in its folder
        String workingDirectory;
        /// The file of MakeClaudeMcpConfig(). A file and not the text itself: the text holds the token, and any user of the machine reads arguments
        String mcpConfigFile;
        /// Empty: the program's default
        String model;
        Optional<double> maxBudgetUsd;
        /// The conversation to go on with; empty starts a new one
        String sessionId;
        /// The person's message
        String text;
    };

    /**
     * @brief How to start the program for @p run, with every restriction of the agent on it: the one tool server of the config file and no other, no
     * built-in tool, the tools of @p table allowed and whatever else denied without a question, no settings, `CLAUDE.md`, hook or command of the
     * person's own, and no API key in its environment (a stray one would turn a person's subscription into API billing).
     *
     * The same restrictions as `build_command` and `child_environment` of tools/agentchat/agentchat_claude_code.py.
     */
    [[nodiscard]] ChildProcessOptions BuildClaudeProcess(const McpTable& table, const AgentChatClaudeRun& run);

    /// The text of the file `--mcp-config` names: the server @p serverName over HTTP at @p url, admitted by @p token. A secret, to be written for
    /// the person alone
    [[nodiscard]] String MakeClaudeMcpConfig(StringView serverName, StringView url, StringView token);

}  // namespace BECore
