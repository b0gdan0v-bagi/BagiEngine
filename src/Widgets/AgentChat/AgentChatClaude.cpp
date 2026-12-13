#include "AgentChatClaude.h"

#include <BECore/Control/JsonWriter.h>
#include <BECore/Mcp/McpTable.h>

namespace BECore {

    namespace {

        constexpr Array<StringView, 2> kRemovedVariables = {"ANTHROPIC_API_KEY", "ANTHROPIC_AUTH_TOKEN"};

        /// @p items with `,` between them, each after @p prefix
        template <typename TItems, typename TName>
        String CommaList(const TItems& items, StringView prefix, TName&& name) {
            String list;
            for (const auto& item : items) {
                if (!list.empty()) {
                    list.push_back(',');
                }
                const StringView text = name(item);
                list.append(prefix.data(), prefix.size());
                list.append(text.data(), text.size());
            }
            return list;
        }

    }  // namespace

    ChildProcessOptions BuildClaudeProcess(const McpTable& table, const AgentChatClaudeRun& run) {
        const String toolPrefix = Format("mcp__{}__", table.GetServerName());
        ChildProcessOptions options;
        options.workingDirectory = run.workingDirectory;
        for (const StringView variable : kRemovedVariables) {
            options.removedVariables.emplace_back(variable);
        }
        Vector<String>& command = options.arguments;
        command = run.command;
        const auto add = [&command](StringView argument) { command.emplace_back(argument); };
        const auto addValue = [&add](StringView flag, StringView value) {
            add(flag);
            add(value);
        };

        add("-p");
        addValue("--output-format", "stream-json");
        add("--verbose");
        add("--include-partial-messages");
        addValue("--mcp-config", run.mcpConfigFile);
        add("--strict-mcp-config");
        addValue("--tools", "");
        addValue("--allowedTools", CommaList(table.GetTools(), toolPrefix, [](const McpTool& tool) { return StringView(tool.name); }));
        addValue("--disallowedTools", CommaList(table.GetDeniedBuiltIns(), {}, [](const String& tool) { return StringView(tool); }));
        addValue("--permission-mode", "dontAsk");
        addValue("--system-prompt", table.GetChatSystemPrompt());
        addValue("--setting-sources", "");
        add("--disable-slash-commands");
        if (!run.model.empty()) {
            addValue("--model", run.model);
        }
        if (run.maxBudgetUsd) {
            addValue("--max-budget-usd", Format("{}", *run.maxBudgetUsd));
        }
        if (!run.sessionId.empty()) {
            addValue("--resume", run.sessionId);
        }
        // Behind `--`, so a message that starts with a dash is still a message
        addValue("--", run.text);
        return options;
    }

    String MakeClaudeMcpConfig(StringView serverName, StringView url, StringView token) {
        String text;
        JsonWriter writer(text);
        writer.BeginObject();
        writer.Key("mcpServers");
        writer.BeginObject();
        writer.Key(serverName);
        writer.BeginObject();
        writer.Key("headers");
        writer.BeginObject();
        writer.Member("Authorization", StringView(Format("Bearer {}", token)));
        writer.EndObject();
        writer.Member("type", "http");
        writer.Member("url", url);
        writer.EndObject();
        writer.EndObject();
        writer.EndObject();
        return text;
    }

}  // namespace BECore
