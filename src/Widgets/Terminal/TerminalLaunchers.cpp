#include "TerminalLaunchers.h"

#include <BECore/FileSystem/ProjectAgentConfig.h>
#include <Widgets/McpConnect/McpTerminalEnvironment.h>

namespace BECore {

    namespace {

        struct LauncherRow {
            TerminalLauncherKind kind;
            StringView key;
            StringView label;
            StringView program;
        };

        constexpr LauncherRow kLaunchers[] = {
            {TerminalLauncherKind::Shell, "shell", "Shell", ""},
            {TerminalLauncherKind::Claude, "claude", "Claude", "claude"},
            {TerminalLauncherKind::OpenCode, "opencode", "OpenCode", "opencode"},
            {TerminalLauncherKind::Gemini, "gemini", "Gemini", "gemini"},
        };

        static_assert(sizeof(kLaunchers) / sizeof(kLaunchers[0]) == EnumUtils<TerminalLauncherKind>::Count(), "a launcher kind needs its row");

        constexpr StringView kLoginFlag = "-l";
        constexpr StringView kInteractiveFlag = "-i";
        constexpr StringView kCommandFlag = "-c";

        /// The editor's server for `claude --mcp-config`, from the chat's own variables: claude expands `${...}` itself, so the token never stands
        /// on a command line, and the server is there in any folder, with or without a `.mcp.json`
        String ClaudeServerConfig() {
            return Format(R"({{"mcpServers":{{"{}":{{"type":"http","url":"${{{}}}","headers":{{"Authorization":"Bearer ${{{}}}"}}}}}}}})", kProjectAgentServerName, kMcpUrlVariable, kMcpTokenVariable);
        }

        /// `claude`'s settings for this start: the project's `.mcp.json` declares the same server from the same variables, so its copy is turned
        /// off rather than asked about or listed twice. Nothing is written to a file
        String ClaudeSettings() {
            return Format(R"({{"disabledMcpjsonServers":["{}"]}})", kProjectAgentServerName);
        }

        /// What follows `exec <program>`: the flags that carry the hint, each part quoted
        String AgentFlags(TerminalLauncherKind kind, TerminalAgentHint agentHint) {
            const String hint = QuoteForShell(GetTerminalAgentHint(agentHint));
            switch (kind) {
                case TerminalLauncherKind::Claude:
                    return Format(" --append-system-prompt {} --mcp-config {} --settings {}", hint, QuoteForShell(ClaudeServerConfig()), QuoteForShell(ClaudeSettings()));
                case TerminalLauncherKind::OpenCode:
                    return Format(" --prompt {}", hint);
                case TerminalLauncherKind::Gemini:
                    // `-i` is `--prompt-interactive`: the prompt runs and the session stays open
                    return Format(" -i {}", hint);
                case TerminalLauncherKind::Shell:
                    break;
            }
            return String();
        }

        const LauncherRow& RowOf(TerminalLauncherKind kind) {
            for (const LauncherRow& row : kLaunchers) {
                if (row.kind == kind) {
                    return row;
                }
            }
            return kLaunchers[0];
        }

    }  // namespace

    StringView GetTerminalLauncherKey(TerminalLauncherKind kind) {
        return RowOf(kind).key;
    }

    Optional<TerminalLauncherKind> FindTerminalLauncherByKey(StringView key) {
        for (const LauncherRow& row : kLaunchers) {
            if (row.key == key) {
                return row.kind;
            }
        }
        return std::nullopt;
    }

    StringView GetTerminalLauncherLabel(TerminalLauncherKind kind) {
        return RowOf(kind).label;
    }

    StringView GetTerminalLauncherProgram(TerminalLauncherKind kind) {
        return RowOf(kind).program;
    }

    TerminalLauncherInfo DescribeTerminalLauncher(TerminalLauncherKind kind, FunctionRef<Optional<String>(StringView)> finder) {
        const LauncherRow& row = RowOf(kind);
        TerminalLauncherInfo info;
        info.kind = kind;
        if (!row.program.empty() && !finder(row.program)) {
            info.available = false;
            info.whyNot = Format("{} was not found on PATH", row.program);
        }
        return info;
    }

    Vector<TerminalLauncherInfo> DescribeTerminalLaunchers(FunctionRef<Optional<String>(StringView)> finder) {
        Vector<TerminalLauncherInfo> infos;
        infos.reserve(EnumUtils<TerminalLauncherKind>::Count());
        for (const LauncherRow& row : kLaunchers) {
            infos.push_back(DescribeTerminalLauncher(row.kind, finder));
        }
        return infos;
    }

    StringView GetTerminalAgentHint(TerminalAgentHint hint) {
        switch (hint) {
            case TerminalAgentHint::Neutral:
                return kEditorAgentHint;
            case TerminalAgentHint::Content:
                return kEditorContentAgentHint;
            case TerminalAgentHint::NoProject:
                return kEditorNoProjectAgentHint;
        }
        return kEditorAgentHint;
    }

    String QuoteForShell(StringView text) {
        constexpr StringView kEmbeddedQuote = "'\\''";
        String quoted;
        quoted.reserve(text.size() + 2);
        quoted.push_back('\'');
        for (const char c : text) {
            if (c == '\'') {
                quoted.append(kEmbeddedQuote.data(), kEmbeddedQuote.size());
            } else {
                quoted.push_back(c);
            }
        }
        quoted.push_back('\'');
        return quoted;
    }

    Vector<String> MakeLauncherArguments(TerminalLauncherKind kind, StringView shellPath, TerminalAgentHint hint) {
        Vector<String> arguments;
        arguments.emplace_back(shellPath.empty() ? kTerminalFallbackShell : shellPath);
        arguments.emplace_back(kLoginFlag);
        const StringView program = GetTerminalLauncherProgram(kind);
        if (!program.empty()) {
            arguments.emplace_back(kInteractiveFlag);
            arguments.emplace_back(kCommandFlag);
            arguments.emplace_back(Format("exec {}{}", program, AgentFlags(kind, hint)));
        }
        return arguments;
    }

}  // namespace BECore
