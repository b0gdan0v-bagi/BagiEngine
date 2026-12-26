#pragma once

#include <BECore/Model/GltfLodWriter.h>
#include <BECore/Model/ModelCheckCommand.h>
#include <BECore/Types/Types.h>
#include <expected>

namespace BECore {

    /// The exit codes of `<exe> --make-model-lods=<file>`: 0 for a file that was written
    inline constexpr int kModelLodExitRefused = 1;  ///< MakeModelLods refused the file or the numbers
    inline constexpr int kModelLodExitUsage = 2;    ///< The arguments are wrong, or a file cannot be read or written

    /// What the arguments ask for
    struct ModelLodRequest {
        String input;
        String output;  ///< may be the input
        ModelLodSettings settings;
    };

    /**
     * @brief `--make-model-lods=<in> --model-lods-out=<out> [--model-lods-levels=N] [--model-lods-ratios=a,b] [--model-lods-screens=a,b,c] [--model-lods-replace]` among the program's arguments
     * (without the program's name)
     *
     * None of them is `nullopt`. The error is the message for the console: a flag without a value or given twice, a value that is no number, an
     * unknown `--model-lods-` flag, or one of the two files missing. The caller exits with `kModelLodExitUsage`. The ranges of the numbers are
     * MakeModelLods' to refuse.
     */
    std::expected<Optional<ModelLodRequest>, String> ParseModelLodArguments(Span<const String> arguments);

    /**
     * @brief MakeModelLods from one real path to another; takes no service, window or GPU
     *
     * A written file is `{"ok":true,"levels":[...],"warnings":[...]}`, a refused one `{"ok":false,"error":"..."}` with nothing written. The error
     * is a file that cannot be read or written.
     */
    std::expected<ModelVerdict, String> MakeModelLodsFile(const ModelLodRequest& request);

    /// MakeModelLodsFile with the line printed to stdout, or the reason to stderr when there is no verdict; returns the exit code
    int RunModelLodCommand(const ModelLodRequest& request);

}  // namespace BECore
