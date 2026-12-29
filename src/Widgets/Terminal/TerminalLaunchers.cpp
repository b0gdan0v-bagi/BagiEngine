#include "TerminalLaunchers.h"

#include <BECore/FileSystem/ProjectAgentConfig.h>
#include <BECore/Utils/AsciiText.h>
#include <BECore/Utils/ChildProcess.h>
#include <BECore/Utils/WindowsProcessText.h>
#include <SDL3/SDL_platform_defines.h>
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

        /// OpenCode's start, `$1` the hint. It is for `/bin/sh`, since `$SHELL` need not read POSIX (fish), and it holds the probe's output so that
        /// the first thing the chat's terminal shows is the agent's own
        constexpr StringView kOpenCodeStartScript =
            R"sh(case "$(opencode --help </dev/null 2>&1)" in *--standalone*) exec opencode --standalone --prompt "$1" ;; *) exec opencode --prompt "$1" ;; esac)sh";

        /// The one argument after `-c`, every part of it quoted; empty for the Shell
        String StartCommand(TerminalLauncherKind kind, TerminalAgentHint agentHint) {
            const StringView program = GetTerminalLauncherProgram(kind);
            const String hint = QuoteForShell(GetTerminalAgentHint(agentHint));
            switch (kind) {
                case TerminalLauncherKind::Claude:
                    return Format("exec {} --append-system-prompt {} --mcp-config {} --settings {}", program, hint, QuoteForShell(ClaudeServerConfig()), QuoteForShell(ClaudeSettings()));
                case TerminalLauncherKind::OpenCode:
                    return Format("exec /bin/sh -c {} sh {}", QuoteForShell(kOpenCodeStartScript), hint);
                case TerminalLauncherKind::Gemini:
                    // `-i` is `--prompt-interactive`: the prompt runs and the session stays open
                    return Format("exec {} -i {}", program, hint);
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

        constexpr Array<StringView, 2> kPowerShells = {"pwsh", "powershell"};
        constexpr StringView kNoBannerFlag = "-NoLogo";
        constexpr StringView kBatchFileExtension = ".cmd";
        constexpr StringView kOldBatchFileExtension = ".bat";
        /// `/d`: no command of the registry's `AutoRun` runs first; `/s`: the outer quotes of what follows `/c` are taken off and the rest is kept
        constexpr StringView kCommandProcessorSwitches = " /d /s /c ";
        constexpr StringView kFindTextProgram = "findstr.exe";
        /// Set in an environment, it takes the current folder out of the search of `cmd.exe` and `CreateProcessW`, whatever its value
        constexpr StringView kNoCurrentDirectoryVariable = "NoDefaultCurrentDirectoryInExePath";

        /// The file name of a Windows path, whatever the platform that builds the line
        StringView WindowsFileName(StringView path) {
            const size_t separator = path.find_last_of("\\/");
            return separator == StringView::npos ? path : path.substr(separator + 1);
        }

        bool IsPowerShell(StringView program) {
            const StringView file = WindowsFileName(program);
            const StringView stem = file.substr(0, file.find_last_of('.'));
            return std::any_of(kPowerShells.begin(), kPowerShells.end(), [stem](StringView shell) { return AsciiText::EqualsIgnoreCase(stem, shell); });
        }

        bool IsBatchFile(StringView program) {
            return AsciiText::EndsWithIgnoreCase(program, kBatchFileExtension) || AsciiText::EndsWithIgnoreCase(program, kOldBatchFileExtension);
        }

        String WithBackslashes(StringView path) {
            String spelled(path);
            std::replace(spelled.begin(), spelled.end(), '/', '\\');
            return spelled;
        }

        /// The flags of an agent's start and their values, those of `StartCommand`
        Vector<Pair<StringView, String>> AgentFlags(TerminalLauncherKind kind, TerminalAgentHint agentHint) {
            const String hint(GetTerminalAgentHint(agentHint));
            switch (kind) {
                case TerminalLauncherKind::Claude:
                    return {{"--append-system-prompt", hint}, {"--mcp-config", ClaudeServerConfig()}, {"--settings", ClaudeSettings()}};
                case TerminalLauncherKind::OpenCode:
                    return {{"--prompt", hint}};
                case TerminalLauncherKind::Gemini:
                    return {{"-i", hint}};
                case TerminalLauncherKind::Shell:
                    break;
            }
            return {};
        }

        /// The line of `cmd.exe` that runs @p program, quoted already, with @p flags
        std::expected<String, String> CommandLineOf(StringView program, const Vector<Pair<StringView, String>>& flags) {
            String line(program);
            for (const Pair<StringView, String>& flag : flags) {
                const std::expected<String, String> value = QuoteForCommandProcessor(flag.second);
                if (!value) {
                    return std::unexpected(value.error());
                }
                line.append(Format(" {} {}", flag.first, *value));
            }
            return line;
        }

        /// OpenCode's start as `kOpenCodeStartScript` makes it: the same probe in the words of `cmd.exe`. `findstr` is named with the folder of the
        /// command processor, since `cmd.exe` looks in the chat's folder first
        std::expected<String, String> OpenCodeCommandLine(StringView program, StringView commandProcessor, const Vector<Pair<StringView, String>>& flags) {
            const size_t separator = commandProcessor.find_last_of('\\');
            String finder(separator == StringView::npos ? StringView() : commandProcessor.substr(0, separator + 1));
            finder.append(kFindTextProgram.data(), kFindTextProgram.size());
            const std::expected<String, String> findText = QuoteForCommandProcessor(finder);
            if (!findText) {
                return std::unexpected(findText.error());
            }
            const std::expected<String, String> shared = CommandLineOf(program, flags);
            const std::expected<String, String> standalone = CommandLineOf(Format("{} --standalone", program), flags);
            if (!shared || !standalone) {
                return std::unexpected(shared ? standalone.error() : shared.error());
            }
            return Format(R"({} --help <nul 2>&1 | {} /c:"--standalone" >nul & if errorlevel 1 ({}) else ({}))", program, *findText, *shared, *standalone);
        }

        Optional<String> FindWithBatchFallback(StringView name, FunctionRef<Optional<String>(StringView)> finder) {
            Optional<String> found = finder(name);
#if defined(SDL_PLATFORM_WINDOWS)
            if (!found) {
                found = finder(Format("{}{}", name, kBatchFileExtension));
            }
#endif
            return found;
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
        if (!GetTerminalLauncherProgram(kind).empty()) {
            arguments.emplace_back(kInteractiveFlag);
            arguments.emplace_back(kCommandFlag);
            arguments.emplace_back(StartCommand(kind, hint));
        }
        return arguments;
    }

    Optional<String> FindTerminalProgram(StringView name) {
        return FindWithBatchFallback(name, [](StringView program) { return FindProgram(program); });
    }

    Optional<String> FindTerminalProgramIn(StringView name, const Vector<String>& folders) {
        return FindWithBatchFallback(name, [&folders](StringView program) { return FindProgramIn(program, folders); });
    }

    String ChooseWindowsShell(FunctionRef<Optional<String>(StringView)> finder, StringView commandProcessor) {
        for (const StringView shell : kPowerShells) {
            if (Optional<String> found = finder(shell)) {
                return std::move(*found);
            }
        }
        return String(commandProcessor);
    }

    std::expected<String, String> QuoteForCommandProcessor(StringView argument) {
        constexpr unsigned char kFirstPrintable = 0x20;
        size_t quotes = 0;
        for (const char letter : argument) {
            if (static_cast<unsigned char>(letter) < kFirstPrintable) {
                return std::unexpected(String("an argument with a control character cannot go through cmd.exe"));
            }
            if (letter == '%' || letter == '!') {
                return std::unexpected(Format("an argument with {} cannot go through cmd.exe: {}", StringView(&letter, 1), argument));
            }
            quotes += letter == '"' ? 1 : 0;
        }
        // A quote of the text turns the quoting of cmd.exe off until the next one, and an odd number leaves it off for what follows
        if (quotes != 0 && (quotes % 2 != 0 || argument.find_first_of("&|<>^()") != StringView::npos)) {
            return std::unexpected(Format("an argument with quotes like this cannot go through cmd.exe: {}", argument));
        }
        String quoted;
        WindowsProcessText::AppendQuotedArgument(quoted, argument);
        return quoted;
    }

    std::expected<TerminalStartLine, String> MakeWindowsLauncherArguments(TerminalLauncherKind kind, StringView program, StringView commandProcessor, TerminalAgentHint hint) {
        const String file = WithBackslashes(program);
        TerminalStartLine start;
        if (kind == TerminalLauncherKind::Shell) {
            start.arguments.push_back(file);
            if (IsPowerShell(file)) {
                start.arguments.emplace_back(kNoBannerFlag);
            }
            return start;
        }
        start.environment.emplace_back(String(kNoCurrentDirectoryVariable), String("1"));
        const Vector<Pair<StringView, String>> flags = AgentFlags(kind, hint);
        const bool probed = kind == TerminalLauncherKind::OpenCode;
        if (!probed && !IsBatchFile(file)) {
            start.arguments.push_back(file);
            for (const Pair<StringView, String>& flag : flags) {
                start.arguments.emplace_back(flag.first);
                start.arguments.push_back(flag.second);
            }
            return start;
        }
        const String processor = WithBackslashes(commandProcessor);
        const std::expected<String, String> quotedProgram = QuoteForCommandProcessor(file);
        if (!quotedProgram) {
            return std::unexpected(quotedProgram.error());
        }
        const std::expected<String, String> line = probed ? OpenCodeCommandLine(*quotedProgram, processor, flags) : CommandLineOf(*quotedProgram, flags);
        if (!line) {
            return std::unexpected(line.error());
        }
        String processorArgument;
        WindowsProcessText::AppendArgument(processorArgument, processor);
        const String command = Format("\"{}\"", *line);
        if (processorArgument.size() + kCommandProcessorSwitches.size() + command.size() > kMaxCommandProcessorLineBytes) {
            return std::unexpected(Format("the line that starts {} is longer than cmd.exe takes", WindowsFileName(file)));
        }
        start.arguments = {processor, String("/d"), String("/s"), String("/c"), command};
        start.verbatimArguments = true;
        return start;
    }

}  // namespace BECore
