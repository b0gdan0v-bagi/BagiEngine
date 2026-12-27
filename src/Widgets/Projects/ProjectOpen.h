#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <expected>

namespace BECore {

    class CommandLine;
    class FileSystem;

    /// Starts a program that outlives this one; the first argument is its file
    using ProgramLauncher = MoveOnlyFunction<std::expected<void, String>(Span<const String> arguments)>;

    /**
     * @brief Starts this program on the project in @p folder, and quits this one when it has no project
     *
     * The quit is a person's (`AppLifecycle::RequestQuit`), which the editor holds back to ask about unsaved changes.
     */
    [[nodiscard]] std::expected<void, String> OpenInNewProgram(StringView folder, const CommandLine& commandLine, const FileSystem& files, ProgramLauncher& launcher);

}  // namespace BECore
