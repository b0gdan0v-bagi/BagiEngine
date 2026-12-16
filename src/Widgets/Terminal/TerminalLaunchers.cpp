#include "TerminalLaunchers.h"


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

    Vector<TerminalLauncherInfo> DescribeTerminalLaunchers(FunctionRef<Optional<String>(StringView)> finder) {
        Vector<TerminalLauncherInfo> infos;
        infos.reserve(EnumUtils<TerminalLauncherKind>::Count());
        for (const LauncherRow& row : kLaunchers) {
            TerminalLauncherInfo info;
            info.kind = row.kind;
            if (!row.program.empty() && !finder(row.program)) {
                info.available = false;
                info.whyNot = Format("{} was not found on PATH", row.program);
            }
            infos.push_back(std::move(info));
        }
        return infos;
    }

    Vector<String> MakeLauncherArguments(TerminalLauncherKind kind, StringView shellPath) {
        Vector<String> arguments;
        arguments.emplace_back(shellPath.empty() ? kTerminalFallbackShell : shellPath);
        arguments.emplace_back(kLoginFlag);
        const StringView program = GetTerminalLauncherProgram(kind);
        if (!program.empty()) {
            arguments.emplace_back(kInteractiveFlag);
            arguments.emplace_back(kCommandFlag);
            arguments.emplace_back(Format("exec {}", program));
        }
        return arguments;
    }

}  // namespace BECore
