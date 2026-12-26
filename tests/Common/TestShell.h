#pragma once

#include <BECore/Types/Types.h>
#include <SDL3/SDL_platform_defines.h>

#if defined(SDL_PLATFORM_WINDOWS)
#include <BECore/File/File.h>
#include <BECore/File/Path.h>
#include <BECore/Utils/ChildProcess.h>
#endif

namespace BECore::Tests {

    /**
     * @brief The POSIX shell that runs a test script: `/bin/sh`, on Windows the one Git brings. Empty where the machine has none, and the
     * test skips itself (`GTEST_SKIP`).
     */
    inline String TestShell() {
#if defined(SDL_PLATFORM_WINDOWS)
        const Optional<String> git = FindProgram("git");
        if (!git) {
            return {};
        }
        // git.exe is in `cmd` or `mingw64/bin` below the folder of the installation, the shell in `usr/bin`
        for (Path folder = Path(*git).Parent().Parent(); !folder.Empty() && !(folder == folder.Parent()); folder = folder.Parent()) {
            const Path shell = folder / "usr/bin/sh.exe";
            if (GetFileInfo(shell.View())) {
                return String(shell.View());
            }
        }
        return {};
#else
        return "/bin/sh";
#endif
    }

    /// The program and arguments that run @p script in `TestShell()`. Git's shell is told where its own tools are: Windows' `PATH` has
    /// other programs of the same names.
    inline Vector<String> TestShellArguments(StringView script) {
#if defined(SDL_PLATFORM_WINDOWS)
        const String line = String("PATH=/usr/bin:$PATH; ") + String(script);
#else
        const String line(script);
#endif
        return {TestShell(), "-c", line};
    }

}  // namespace BECore::Tests
