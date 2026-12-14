#pragma once

#include <BECore/Types/Types.h>
#include <expected>

namespace BECore {

    /// The exit codes of `<exe> --check-model=<file>`: 0 for a file the engine reads
    inline constexpr int kModelCheckExitRefused = 1;  ///< ImportGlb refused the file
    inline constexpr int kModelCheckExitUsage = 2;    ///< The arguments are wrong or the file cannot be read: there is no verdict

    /// What a check says about a file it could read
    struct ModelVerdict {
        String json;       ///< one object on one line, no newline at the end
        int exitCode = 0;  ///< 0 or kModelCheckExitRefused
    };

    /**
     * @brief The file named by `--check-model=<file>` among the program's arguments (without the program's name)
     *
     * No `--check-model` is `nullopt`. The error is the message for the console: no value, an empty one, or the flag given twice. The
     * caller exits with `kModelCheckExitUsage`.
     */
    std::expected<Optional<String>, String> ParseModelCheckArguments(Span<const String> arguments);

    /**
     * @brief What ImportGlb makes of the file at @p path, a real path; takes no service, window or GPU
     *
     * A file it reads is `{"ok":true,...}` with the counts of `meshes`, `vertices` and `triangles` (over every primitive of every mesh, as
     * the engine holds them: levels of detail included, a shared mesh counted once), `materials`, `images`, `skins`, `joints` (of the
     * largest skin), `clips` and the `warnings`. A refused one is `{"ok":false,"error":"<the sentence of ImportGlb>"}`. The error is a
     * file that cannot be read.
     */
    std::expected<ModelVerdict, String> CheckModelFile(StringView path);

    /// CheckModelFile with the line printed to stdout, or the reason to stderr when there is no verdict; returns the exit code
    int RunModelCheckCommand(StringView path);

}  // namespace BECore
