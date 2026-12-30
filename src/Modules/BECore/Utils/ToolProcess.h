#pragma once

#include <BECore/Types/Types.h>
#include <atomic>
#include <cstdint>
#include <expected>

namespace BECore {

    /// Default time a tool may run, long enough for the largest shader of the engine and short enough to end a hung compiler in a cook
    inline constexpr uint32_t kDefaultToolTimeoutMs = 120'000;

    /// Default size of each of the two outputs of a tool
    inline constexpr size_t kDefaultToolOutputBytes = 1024 * 1024;

    struct ToolRunLimits {
        uint32_t timeoutMs = kDefaultToolTimeoutMs;
        /// Of standard output and of standard error each; a tool that writes more is stopped and refused
        size_t maxOutputBytes = kDefaultToolOutputBytes;
        /// Looked at while the tool runs: once another thread sets it, the tool is killed and the run is an error. Null: nothing cancels it
        const std::atomic<bool>* cancel = nullptr;
    };

    struct ToolResult {
        int exitCode = 0;
        String standardOutput;
        String standardError;
    };

    /**
     * @brief Runs a program to its end and collects its output.
     *
     * No shell: @p argv[0] is the program, a name without a folder is found as `ResolveStartProgram` (`ChildProcess.h`) says, and the other
     * entries reach it as they are, so a path with a space or a quote needs no escaping. The tool has no standard input. Its two outputs are read
     * as they come, so a tool that fills one pipe never blocks the other.
     *
     * A non-zero exit code is a result, not an error: the caller reads the exit code and the text of the tool. An error is a program that could not
     * be started, one that ran past @p limits.timeoutMs, wrote more than @p limits.maxOutputBytes or was cancelled (killed first in all
     * three), a batch file on Windows, and a platform without processes (the web, a phone).
     *
     * Main thread or a worker; blocks the caller until the tool ends.
     */
    [[nodiscard]] std::expected<ToolResult, String> RunTool(Span<const StringView> argv, const ToolRunLimits& limits = {});

    /**
     * @brief Starts a program that goes on after this one ends, with no standard streams, and forgets it: nothing tells how it ended.
     *
     * No shell, @p argv as in RunTool, held as the strings a caller builds. The error is a program that could not be started, or a platform without
     * processes.
     */
    [[nodiscard]] std::expected<void, String> StartDetachedProgram(Span<const String> argv);

    /**
     * @brief Hands @p url (a web page, a `file://` folder or file) to what the system opens it with. The caller has decided that it may be opened.
     *
     * The error is the text of SDL alone, for the caller's sentence. It needs no processes, so it works on the web and on a phone too.
     */
    [[nodiscard]] std::expected<void, String> OpenWithSystem(StringView url);

    struct EnvironmentVariable {
        String name;
        String value;
    };

    /// StartDetachedProgram() of a program whose environment is this one's with @p variables set. A value may be a secret: the error names no value
    [[nodiscard]] std::expected<void, String> StartDetachedProgramWith(Span<const String> argv, Span<const EnvironmentVariable> variables);

    /// The value of the environment variable @p name, which is removed, so that no process started afterwards inherits it. Nothing when it is not set or empty.
    /// Only before the program has a second thread
    [[nodiscard]] Optional<String> TakeEnvironmentVariable(const char* name);

    /**
     * @brief Where a command line tool of the shader pipeline (`slangc`, `spirv-cross`) is.
     *
     * `<VULKAN_SDK>/bin/<name>` (`Bin\<name>.exe` on Windows) when that file is there, else @p name itself, which `RunTool` finds. A candidate is
     * taken when `<candidate> -version` starts and ends (its exit code is not read: `spirv-cross` prints its version and exits with a usage error).
     * No tool, or a platform without processes: nullopt.
     */
    [[nodiscard]] Optional<String> FindShaderTool(StringView name);

}  // namespace BECore
