#include "TerminalLaunchers.h"

#include <BECore/File/Path.h>
#include <BECore/Utils/AsciiText.h>
#include <BECore/Utils/ChildProcess.h>
#include <BECore/Utils/WindowsProcessText.h>
#include <SDL3/SDL_platform_defines.h>
#include <Widgets/McpConnect/EditorAgents.h>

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

        /// An argument of an agent's start, expanded
        struct StartArgument {
            String text;
            bool plain = false;   ///< written into a line as it is
            bool probed = false;  ///< given only when the program's help lists the agent's `ifHelp` text
        };

        /// No shell reads anything into such a word, so a line has it unquoted. A text with a substitution is none, by its `$`
        bool IsPlainWord(StringView word) {
            const bool starts = !word.empty() && (word.front() == '-' || AsciiText::IsAlpha(word.front()) || AsciiText::IsDigit(word.front()));
            return starts && std::all_of(word.begin(), word.end(), &AsciiText::IsNameCharacter);
        }

        Vector<StartArgument> ExpandArguments(const EditorAgent& agent, StringView url, TerminalAgentHint agentHint) {
            const StringView hint = GetTerminalAgentHint(agentHint);
            Vector<StartArgument> arguments;
            arguments.reserve(agent.arguments.size());
            for (const EditorAgentArgument& argument : agent.arguments) {
                arguments.push_back({ExpandEditorAgentText(argument.value, url, hint), IsPlainWord(argument.value), !argument.ifHelp.empty()});
            }
            return arguments;
        }

        /// The one `ifHelp` text of @p agent, empty when no argument has one
        StringView ProbedTextOf(const EditorAgent& agent) {
            for (const EditorAgentArgument& argument : agent.arguments) {
                if (!argument.ifHelp.empty()) {
                    return argument.ifHelp;
                }
            }
            return {};
        }

        /// The one argument after `-c`
        String StartCommand(const EditorAgent& agent, StringView url, TerminalAgentHint hint) {
            const Vector<StartArgument> arguments = ExpandArguments(agent, url, hint);
            const StringView probed = ProbedTextOf(agent);
            if (probed.empty()) {
                String command = Format("exec {}", agent.program);
                for (const StartArgument& argument : arguments) {
                    command.append(Format(" {}", argument.plain ? argument.text : QuoteForShell(argument.text)));
                }
                return command;
            }
            // The script names a quoted argument by its place among the words after `sh`, so both of its commands give the same one
            String withProbed = Format("exec {}", agent.program);
            String without = withProbed;
            String words;
            uint32_t number = 0;
            constexpr uint32_t kFirstBracedParameter = 10;
            for (const StartArgument& argument : arguments) {
                String word = argument.text;
                if (!argument.plain) {
                    words.append(Format(" {}", QuoteForShell(argument.text)));
                    ++number;
                    word = number < kFirstBracedParameter ? Format("\"${}\"", number) : Format("\"${{{}}}\"", number);
                }
                withProbed.append(Format(" {}", word));
                if (!argument.probed) {
                    without.append(Format(" {}", word));
                }
            }
            const String script = Format(R"sh(case "$({} --help </dev/null 2>&1)" in *{}*) {} ;; *) {} ;; esac)sh", agent.program, probed, withProbed, without);
            return Format("exec /bin/sh -c {} sh{}", QuoteForShell(script), words);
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
        /// `/d`: no command of the registry's `AutoRun` runs first; `/s`: the outer quotes of what follows `/c` are taken off and the rest is kept
        constexpr StringView kCommandProcessorSwitches = " /d /s /c ";
        constexpr StringView kFindTextProgram = "findstr.exe";
        /// Set in an environment, it takes the current folder out of the search of `cmd.exe` and `CreateProcessW`, whatever its value
        constexpr StringView kNoCurrentDirectoryVariable = "NoDefaultCurrentDirectoryInExePath";

        bool IsPowerShell(StringView program) {
            const StringView file = PathFilenameAnySeparator(program);
            const StringView stem = file.substr(0, file.find_last_of('.'));
            return std::any_of(kPowerShells.begin(), kPowerShells.end(), [stem](StringView shell) { return AsciiText::EqualsIgnoreCase(stem, shell); });
        }

        String WithBackslashes(StringView path) {
            String spelled(path);
            std::replace(spelled.begin(), spelled.end(), '/', '\\');
            return spelled;
        }

        /// The line of `cmd.exe` that runs @p program, quoted already, with @p arguments
        std::expected<String, String> CommandLineOf(StringView program, const Vector<StartArgument>& arguments, bool withProbed) {
            String line(program);
            for (const StartArgument& argument : arguments) {
                if (argument.probed && !withProbed) {
                    continue;
                }
                if (argument.plain) {
                    line.append(Format(" {}", argument.text));
                    continue;
                }
                const std::expected<String, String> value = QuoteForCommandProcessor(argument.text);
                if (!value) {
                    return std::unexpected(value.error());
                }
                line.append(Format(" {}", *value));
            }
            return line;
        }

        /// The probe of `StartCommand` in the words of `cmd.exe`. `findstr` is named with the folder of the command processor, since `cmd.exe`
        /// looks in the chat's folder first
        std::expected<String, String> ProbeCommandLine(StringView program, StringView commandProcessor, StringView probed, const Vector<StartArgument>& arguments) {
            const size_t separator = commandProcessor.find_last_of('\\');
            String finder(separator == StringView::npos ? StringView() : commandProcessor.substr(0, separator + 1));
            finder.append(kFindTextProgram.data(), kFindTextProgram.size());
            const std::expected<String, String> findText = QuoteForCommandProcessor(finder);
            if (!findText) {
                return std::unexpected(findText.error());
            }
            const std::expected<String, String> without = CommandLineOf(program, arguments, false);
            const std::expected<String, String> withProbed = CommandLineOf(program, arguments, true);
            if (!without || !withProbed) {
                return std::unexpected(without ? withProbed.error() : without.error());
            }
            return Format(R"({} --help <nul 2>&1 | {} /c:"{}" >nul & if errorlevel 1 ({}) else ({}))", program, *findText, probed, *without, *withProbed);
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

    Vector<String> MakeLauncherArguments(const EditorAgent* agent, StringView url, StringView shellPath, TerminalAgentHint hint) {
        Vector<String> arguments;
        arguments.emplace_back(shellPath.empty() ? kTerminalFallbackShell : shellPath);
        arguments.emplace_back(kLoginFlag);
        if (agent != nullptr) {
            arguments.emplace_back(kInteractiveFlag);
            arguments.emplace_back(kCommandFlag);
            arguments.emplace_back(StartCommand(*agent, url, hint));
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
            // A batch file is no shell: the pty refuses to start one
            if (Optional<String> found = finder(shell); found && !WindowsProcessText::IsBatchFile(*found)) {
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

    std::expected<TerminalStartLine, String> MakeWindowsLauncherArguments(const EditorAgent* agent, StringView program, StringView commandProcessor, StringView url, TerminalAgentHint hint) {
        const String file = WithBackslashes(program);
        TerminalStartLine start;
        if (agent == nullptr) {
            start.arguments.push_back(file);
            if (IsPowerShell(file)) {
                start.arguments.emplace_back(kNoBannerFlag);
            }
            return start;
        }
        start.environment.emplace_back(String(kNoCurrentDirectoryVariable), String("1"));
        const Vector<StartArgument> arguments = ExpandArguments(*agent, url, hint);
        const StringView probed = ProbedTextOf(*agent);
        if (probed.empty() && !WindowsProcessText::IsBatchFile(file)) {
            start.arguments.push_back(file);
            for (const StartArgument& argument : arguments) {
                start.arguments.push_back(argument.text);
            }
            return start;
        }
        const String processor = WithBackslashes(commandProcessor);
        const std::expected<String, String> quotedProgram = QuoteForCommandProcessor(file);
        if (!quotedProgram) {
            return std::unexpected(quotedProgram.error());
        }
        const std::expected<String, String> line = probed.empty() ? CommandLineOf(*quotedProgram, arguments, true) : ProbeCommandLine(*quotedProgram, processor, probed, arguments);
        if (!line) {
            return std::unexpected(line.error());
        }
        String processorArgument;
        WindowsProcessText::AppendArgument(processorArgument, processor);
        const String command = Format("\"{}\"", *line);
        if (processorArgument.size() + kCommandProcessorSwitches.size() + command.size() > kMaxCommandProcessorLineBytes) {
            return std::unexpected(Format("the line that starts {} is longer than cmd.exe takes", PathFilenameAnySeparator(file)));
        }
        start.arguments = {processor, String("/d"), String("/s"), String("/c"), command};
        start.verbatimArguments = true;
        return start;
    }

}  // namespace BECore
