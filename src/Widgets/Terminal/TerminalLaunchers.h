#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/FunctionRef.h>
#include <cstddef>
#include <cstdint>
#include <expected>

namespace BECore {

    /// What a new chat can run
    CORE_ENUM(TerminalLauncherKind, uint8_t, Shell, Claude, OpenCode, Gemini)

    /// What an agent is told when it starts: where it runs and what to use. ASCII and no single quote, so a CLI shows it as written;
    /// `QuoteForShell` still quotes it for the start line. This is the neutral one: a developer's chat in a checkout, where the task may be code
    inline constexpr StringView kEditorAgentHint = "You run inside the BagiEngine editor. The MCP server bagi-editor is connected: its tools read and change the project that is open in the "
                                                   "editor. Prefer them to guessing from files or to unrelated tools.";

    /// The hint of a chat whose task is the open content (a project, the editor app, an app that says so): the same five points as the `AGENTS.md` of a project
    /// (`ProjectAgentConfig.h`). As `kEditorAgentHint`, and also no `"` and no `\`: `tools/control/eval/eval_agent.py` reads it from this header
    /// as one or more adjacent string literals, with no C++ parser
    inline constexpr StringView kEditorContentAgentHint =
        "You run inside the BagiEngine editor, and your task is the content that is open in it: scenes, screens, configs and scripts. The MCP server bagi-editor is connected. "
        "Start with guide() and howto(query); its prompts list the common tasks. Change the content only through the tools of that server: do not edit content files by hand "
        "and do not change engine code. If the tools are missing or cannot do the task, say so and ask.";

    /// The hint of a chat in an editor that has no projects at all (a sealed package that offers no `project.new`: the demo's editor app): the content hint, and
    /// what that editor lacks, where a save goes and where an app of one's own is made. It spells the page of `kPlainEditorPageUrl` (EditorHost.h), which a
    /// test holds. Same text rules as `kEditorContentAgentHint`, so no apostrophes
    inline constexpr StringView kEditorNoProjectAgentHint =
        "You run inside the BagiEngine editor, and your task is the content that is open in it: scenes, screens, configs and scripts. The MCP server bagi-editor is connected. "
        "Start with guide() and howto(query); its prompts list the common tasks. Change the content only through the tools of that server: do not edit content files by hand "
        "and do not change engine code. This editor has no projects: its File menu has no New app and no Open project, and it has no Export, so never send the person to them. "
        "What is saved stays in this editor for this engine version only, and an update starts again from the shipped content: say so when the person wants to keep a result. "
        "An app of their own is made in the plain BagiEngine editor, a separate program: the person downloads its Mac app from https://engine.bagiz.dev/editor-macos/ "
        "with an approved account of that site, or chooses File, Get the editor to make an app. If the tools are missing or cannot do the task, say so and ask.";

    /// Which of the three texts a chat starts with
    CORE_ENUM(TerminalAgentHint, uint8_t, Neutral, Content, NoProject)

    /// The text of @p hint
    [[nodiscard]] StringView GetTerminalAgentHint(TerminalAgentHint hint);

    /// The shell that starts when `$SHELL` names none
    inline constexpr StringView kTerminalFallbackShell = "/bin/zsh";

    /// What runs a batch file when `%COMSPEC%` names no command processor
    inline constexpr StringView kTerminalFallbackCommandProcessor = "cmd.exe";

    /// The longest command line `cmd.exe` takes
    inline constexpr size_t kMaxCommandProcessorLineBytes = 8191;

    /// The stable key of @p kind, the one `terminal.json` holds (`shell`, `claude`, `opencode`, `gemini`)
    [[nodiscard]] StringView GetTerminalLauncherKey(TerminalLauncherKind kind);

    /// The kind a key of `terminal.json` names; none for any other text
    [[nodiscard]] Optional<TerminalLauncherKind> FindTerminalLauncherByKey(StringView key);

    /// The name in the New chat dialog and the first words of a chat's title; the Shell's is only the fallback, the window says the shell's own name
    [[nodiscard]] StringView GetTerminalLauncherLabel(TerminalLauncherKind kind);

    /// The program an agent kind runs (`claude`, `opencode`, `gemini`); empty for the Shell
    [[nodiscard]] StringView GetTerminalLauncherProgram(TerminalLauncherKind kind);

    /// Whether a launcher can start now, and when it cannot, a sentence that names the program
    struct TerminalLauncherInfo {
        TerminalLauncherKind kind = TerminalLauncherKind::Shell;
        bool available = true;
        String whyNot;
    };

    /// The same for one kind: looks up its program only
    [[nodiscard]] TerminalLauncherInfo DescribeTerminalLauncher(TerminalLauncherKind kind, FunctionRef<Optional<String>(StringView)> finder);

    /// Looks up the program of each agent through @p finder (`FindTerminalProgram` in the editor); the Shell is always available. One entry per kind, in the order of the enum
    [[nodiscard]] Vector<TerminalLauncherInfo> DescribeTerminalLaunchers(FunctionRef<Optional<String>(StringView)> finder);

    /// @p text as one word of `sh -c`: in single quotes, an embedded `'` as `'\''`, so nothing in it is expanded, split or run
    [[nodiscard]] String QuoteForShell(StringView text);

    /**
     * @brief The program and arguments of a chat: the Shell is `<shell> -l`, an agent `<shell> -l -i -c "exec <program> <flags>"` (OpenCode through `/bin/sh`).
     *
     * The login shell gives an agent the `PATH` a login profile sets (an editor started from the Finder has a minimal one). The one argument after
     * `-c` is fixed text built here, every part of it through `QuoteForShell`. Claude gets the hint as `--append-system-prompt` and the
     * `bagi-editor` server as `--mcp-config` read from the chat's `BAGI_MCP_*` variables, with the project's `.mcp.json` copy of it turned off
     * (`--settings` with `disabledMcpjsonServers`), so it works in any folder, asks nothing and knows the editor's tools from its first turn; OpenCode and Gemini get the hint as their first prompt.
     * OpenCode's `-c` argument is `exec /bin/sh -c '<script>' sh '<hint>'`: the script runs `opencode --standalone` when `opencode --help` lists that
     * flag, and `opencode` without it otherwise, so that a version with a shared background service starts a private one, which has the chat's variables.
     * An empty @p shellPath is `kTerminalFallbackShell`.
     */
    [[nodiscard]] Vector<String> MakeLauncherArguments(TerminalLauncherKind kind, StringView shellPath, TerminalAgentHint hint);

    /// The file that runs the program @p name: `FindProgram`. On Windows an npm install leaves only a batch file, so `<name>.cmd` is taken when no
    /// folder holds the `.exe`
    [[nodiscard]] Optional<String> FindTerminalProgram(StringView name);

    /// `FindTerminalProgram` over @p folders
    [[nodiscard]] Optional<String> FindTerminalProgramIn(StringView name, const Vector<String>& folders);

    /// The shell of a Windows chat: `pwsh`, else `powershell`, both looked up through @p finder, else @p commandProcessor. `$SHELL` is not read
    /// there: an editor started from Git Bash has it set
    [[nodiscard]] String ChooseWindowsShell(FunctionRef<Optional<String>(StringView)> finder, StringView commandProcessor);

    /// @p argument in quotes for a line that `cmd.exe` reads and the program then splits by the rules of the C runtime. The error says why `cmd.exe`
    /// would not keep it one piece of data: it expands `%` and `!` inside quotes too, a quote of the text ends its own quoting, a line break ends
    /// the command
    [[nodiscard]] std::expected<String, String> QuoteForCommandProcessor(StringView argument);

    /// How to start a chat's program
    struct TerminalStartLine {
        Vector<String> arguments;
        /// `PtyOptions::verbatimArguments`; only a Windows line sets it
        bool verbatimArguments = false;
        /// What the program needs beyond what every chat is given
        Vector<Pair<String, String>> environment;
    };

    /**
     * @brief The Windows counterpart of `MakeLauncherArguments`, for a @p program already found: the shell's file, or the agent's `.exe` or `.cmd`.
     *
     * The Shell is the program, PowerShell without its banner. An agent's `.exe` is started itself, with the same flags as elsewhere (no login
     * shell: Windows has no login profile for `PATH`). A batch file, and OpenCode in any form, go through `<commandProcessor> /d /s /c "..."`;
     * OpenCode's line asks `opencode --help` for `--standalone` there first. Every agent, an `.exe` too, gets
     * `NoDefaultCurrentDirectoryInExePath` in its `environment`: what it or its shim starts by a bare name is then not taken from the chat's folder, which
     * may be a project from somebody else. The Shell keeps the person's own search. An error is a sentence: the line would be read as something else, or is
     * longer than `kMaxCommandProcessorLineBytes`.
     */
    [[nodiscard]] std::expected<TerminalStartLine, String> MakeWindowsLauncherArguments(TerminalLauncherKind kind, StringView program, StringView commandProcessor, TerminalAgentHint hint);

}  // namespace BECore
