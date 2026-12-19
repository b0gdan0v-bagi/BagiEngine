#include "McpConnectSetup.h"

#include <BECore/FileSystem/ProjectAgentConfig.h>
#if BE_WITH_REMOTE_CONTROL
#include <RemoteControl/McpServer.h>
#endif

namespace BECore {

    namespace {

        struct AgentRow {
            McpConnectAgent agent;
            StringView key;
            StringView label;
        };

        constexpr AgentRow kAgents[] = {
            {McpConnectAgent::ClaudeCode, "claude-code", "Claude Code"},
            {McpConnectAgent::OpenCode, "opencode", "OpenCode"},
            {McpConnectAgent::GeminiCli, "gemini-cli", "Gemini CLI"},
            {McpConnectAgent::Other, "other", "Other MCP client"},
        };

        static_assert(sizeof(kAgents) / sizeof(kAgents[0]) == EnumUtils<McpConnectAgent>::Count(), "an agent needs its row");

        constexpr StringView kCommentPrefix = "# ";
        // Pasted into a zsh that takes no comments, the line is still a command: it holds no quote, backtick or other shell syntax
        constexpr StringView kOpenCodeStartNote = "\n# OpenCode 2: start it as opencode --standalone, the shared background service does not see these variables.\n";
        constexpr int64_t kSecondsPerMinute = 60;
        constexpr int64_t kSecondsPerHour = 3600;
        constexpr int64_t kSecondsPerDay = 86400;

        const AgentRow& RowOf(McpConnectAgent agent) {
            for (const AgentRow& row : kAgents) {
                if (row.agent == agent) {
                    return row;
                }
            }
            return kAgents[0];
        }

        String MakeExportLines(uint16_t port, StringView token) {
            return Format("export BAGI_MCP_URL=http://127.0.0.1:{}/mcp\nexport BAGI_MCP_TOKEN={}\n", port, token);
        }

        // The block as comment lines: pasted whole into a shell it does nothing, and the person strips the marks when saving it as the file
        void AppendCommented(String& text, StringView block) {
            while (!block.empty()) {
                const size_t end = block.find('\n');
                const StringView line = block.substr(0, end);
                text.append(kCommentPrefix.data(), line.empty() ? 1 : kCommentPrefix.size());
                text.append(line.data(), line.size());
                text.push_back('\n');
                block = end == StringView::npos ? StringView() : block.substr(end + 1);
            }
        }

        String MakeFileSetup(uint16_t port, StringView token, StringView startNote, StringView fileName, StringView block) {
            String text = MakeExportLines(port, token);
            text.append(startNote.data(), startNote.size());
            const String heading = Format("\n# {} of the project folder, without the marks (a project made by the editor has it):\n", fileName);
            text.append(heading.data(), heading.size());
            AppendCommented(text, block);
            return text;
        }

    }  // namespace

    StringView GetMcpConnectAgentKey(McpConnectAgent agent) {
        return RowOf(agent).key;
    }

    Optional<McpConnectAgent> FindMcpConnectAgentByKey(StringView key) {
        for (const AgentRow& row : kAgents) {
            if (row.key == key) {
                return row.agent;
            }
        }
        return std::nullopt;
    }

    StringView GetMcpConnectAgentLabel(McpConnectAgent agent) {
        return RowOf(agent).label;
    }

    String MakeMcpConnectSetup(McpConnectAgent agent, uint16_t port, StringView token) {
        switch (agent) {
            case McpConnectAgent::ClaudeCode:
#if BE_WITH_REMOTE_CONTROL
                return MakeMcpSetupText(port, token);
#else
                return String();  // no server in this build, so no panel asks
#endif
            case McpConnectAgent::OpenCode:
                return MakeFileSetup(port, token, kOpenCodeStartNote, "opencode.json", kOpenCodeJson);
            case McpConnectAgent::GeminiCli:
                return MakeFileSetup(port, token, StringView(), ".gemini/settings.json", kGeminiSettingsJson);
            case McpConnectAgent::Other:
                break;
        }
        String text = Format("# URL: http://127.0.0.1:{}/mcp\n# Header: Authorization: Bearer {}\n", port, token);
        text.append(MakeExportLines(port, token));
        return text;
    }

    String FormatMcpCallAge(Optional<int64_t> seconds) {
        if (!seconds) {
            return String("never");
        }
        const int64_t age = *seconds < 0 ? 0 : *seconds;
        if (age < kSecondsPerMinute) {
            return Format("{} s ago", age);
        }
        if (age < kSecondsPerHour) {
            return Format("{} min ago", age / kSecondsPerMinute);
        }
        if (age < kSecondsPerDay) {
            return Format("{} h ago", age / kSecondsPerHour);
        }
        return Format("{} d ago", age / kSecondsPerDay);
    }

}  // namespace BECore
