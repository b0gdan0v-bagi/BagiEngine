#pragma once

#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <expected>

namespace BECore {

    class FileSystem;

    /// The command that lists the workers of a checkout, relative to the checkout's root
    inline constexpr StringView kTodoWorkersScript = "tools/todo/worker.py";

    /// The child may need a long first run: the loader downloads the CLI when it has changed
    inline constexpr uint32_t kTodoWorkersTimeoutSeconds = 90;
    /// The answer is 15 to 110 KB; past this the CLI is not the one this build knows
    inline constexpr size_t kMaxTodoWorkersAnswerBytes = 4 * 1024 * 1024;
    /// Short: closing the editor waits for a child that ignores the request to end
    inline constexpr uint32_t kTodoWorkersKillGraceMs = 500;
    /// The end of standard error that goes into the sentence of a failure
    inline constexpr size_t kMaxTodoWorkersErrorBytes = 200;

    /// What to start to read the workers
    struct TodoWorkersLaunch {
        /// The program and its arguments as they reach it; no shell reads them
        Vector<String> arguments;
        /// The checkout root: the CLI reads its `.env` and finds its worker folders from there
        String workingDirectory;
        uint32_t timeoutSeconds = kTodoWorkersTimeoutSeconds;
        size_t maxAnswerBytes = kMaxTodoWorkersAnswerBytes;
    };

    /**
     * @brief Where the Workers tab gets the answer of `worker.py list --json --store --usage` from; main thread only
     *
     * One read at a time. The answer is the text of standard output, or a sentence for the tab (never the output itself): the output is a remote
     * program's, so a failure's sentence names the code and the end of standard error, cut.
     */
    class ITodoWorkersSource {
    public:
        virtual ~ITodoWorkersSource() = default;

        /// Whether there is a command to run: false in a build with no `tools/todo/worker.py` beside the engine
        [[nodiscard]] virtual bool IsAvailable() const = 0;

        /// Starts a read; the error says why none could start (no command, one runs already, no process could be made)
        [[nodiscard]] virtual std::expected<void, String> Start() = 0;

        /// The finished read, once; nullopt while it runs or when none was started
        [[nodiscard]] virtual Optional<std::expected<String, String>> TakeAnswer() = 0;

        /// Ends a running read; no answer follows
        virtual void Cancel() = 0;

        [[nodiscard]] virtual bool IsRunning() const = 0;
    };

    /// The command line of a read: `<python> <script> list --json --store --usage`, @p root as the working directory
    [[nodiscard]] TodoWorkersLaunch BuildTodoWorkersLaunch(StringView python, StringView script, StringView root);

    /// The checkout root for @p script (the file `tools/todo/worker.py` as found): its folder, or, when that folder is named `engine` and
    /// its parent holds a `.git` (@p hasGit is asked for a folder), the parent, so a game lists its own workers
    [[nodiscard]] String ResolveTodoWorkersRoot(StringView script, FunctionRef<bool(StringView)> hasGit);

    /// The Python of the read: @p configured (`$BAGI_PYTHON`) when it is not empty, else `python` on Windows and `python3` elsewhere. Never
    /// `pythonw`, which has no standard output
    [[nodiscard]] String TodoWorkersPython(StringView configured, bool windows);

    /// A source that runs @p launch; always available
    [[nodiscard]] UniquePtr<ITodoWorkersSource> MakeTodoWorkersSource(TodoWorkersLaunch launch);

    /// The source of the desktop editor: the checkout of the engine (or of the game that carries it) found among the program's roots of
    /// @p files; not available (and refusing to start) when none of them has a `tools/todo/worker.py`
    [[nodiscard]] UniquePtr<ITodoWorkersSource> MakeDesktopTodoWorkersSource(const FileSystem& files);

}  // namespace BECore
