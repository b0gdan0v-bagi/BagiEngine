#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/FunctionRef.h>
#include <cstdint>

namespace BECore {

    /// What a new Terminal tab can run
    CORE_ENUM(TerminalLauncherKind, uint8_t, Shell, Claude, OpenCode, Gemini)

    /// The shell that starts when `$SHELL` names none
    inline constexpr StringView kTerminalFallbackShell = "/bin/zsh";

    /// The stable key of @p kind, the one `terminal.json` holds (`shell`, `claude`, `opencode`, `gemini`)
    [[nodiscard]] StringView GetTerminalLauncherKey(TerminalLauncherKind kind);

    /// The kind a key of `terminal.json` names; none for any other text
    [[nodiscard]] Optional<TerminalLauncherKind> FindTerminalLauncherByKey(StringView key);

    /// The name on the "+" list and the first words of a tab's title; the Shell's is only the fallback, the tab says the shell's own name
    [[nodiscard]] StringView GetTerminalLauncherLabel(TerminalLauncherKind kind);

    /// The program an agent kind runs (`claude`, `opencode`, `gemini`); empty for the Shell
    [[nodiscard]] StringView GetTerminalLauncherProgram(TerminalLauncherKind kind);

    /// Whether a launcher can start now, and when it cannot, a sentence that names the program
    struct TerminalLauncherInfo {
        TerminalLauncherKind kind = TerminalLauncherKind::Shell;
        bool available = true;
        String whyNot;
    };

    /// Looks up the program of each agent through @p finder (`FindProgram` in the editor); the Shell is always available. One entry per kind, in the order of the enum
    [[nodiscard]] Vector<TerminalLauncherInfo> DescribeTerminalLaunchers(FunctionRef<Optional<String>(StringView)> finder);

    /**
     * @brief The program and arguments of a tab: the Shell is `<shell> -l`, an agent `<shell> -l -i -c "exec <program>"`.
     *
     * The login shell gives an agent the `PATH` a login profile sets (an editor started from the Finder has a minimal one), and the program is
     * a fixed name inside one argument, so nothing is split by a shell here. An empty @p shellPath is `kTerminalFallbackShell`.
     */
    [[nodiscard]] Vector<String> MakeLauncherArguments(TerminalLauncherKind kind, StringView shellPath);

}  // namespace BECore
