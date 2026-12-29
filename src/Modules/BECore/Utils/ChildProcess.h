#pragma once

#include <BECore/Threading/Mutex.h>
#include <BECore/Threading/Thread.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <BECore/Utils/PassKey.h>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <expected>

namespace BECore {

    namespace Detail {
        class IChildPipes;
    }

    /// The longest line of standard output by default: large, because a line of an agent's stream holds the picture a tool answered
    inline constexpr size_t kDefaultChildLineBytes = 32 * 1024 * 1024;

    /// How much of the end of standard error is kept by default, for the message of a failure
    inline constexpr size_t kDefaultChildErrorTailBytes = 4 * 1024;

    /// The time between the request to end and the kill, by default
    inline constexpr uint32_t kDefaultChildKillGraceMs = 3000;

    struct ChildProcessOptions {
        /// The program and its arguments, as they reach it: no shell reads them. A program without a folder is found as `ResolveStartProgram` says
        Vector<String> arguments;
        /// The folder the program starts in; empty: the one of this process
        String workingDirectory;
        /// Names of variables the program does not inherit
        Vector<String> removedVariables;
        /// A longer line is dropped whole: a cut line of a structured stream is of no use
        size_t maxLineBytes = kDefaultChildLineBytes;
        size_t errorTailBytes = kDefaultChildErrorTailBytes;
        /// `Poll` gives the lines of standard error too, among those of standard output as they arrive
        bool errorLines = false;
        uint32_t killGraceMs = kDefaultChildKillGraceMs;
        /// Called when there is something for `Poll`: new lines, or the end. On the reading thread, so it must be safe there (waking a sleeping loop)
        MoveOnlyFunction<void()> onActivity;
    };

    /**
     * @brief A program that runs beside this one and whose output is read while it runs. For one that ends by itself soon, `RunTool` is simpler.
     *
     * The program has no standard input. A thread of the object reads both outputs, so neither pipe fills up and the main thread never waits:
     * `Poll` takes what has arrived. On POSIX the program leads a process group of its own, and ending it ends everything it started.
     *
     * A program named with its folder also finds that folder at the end of its `PATH`: a script installed beside its interpreter runs when this
     * process was started with a `PATH` that holds neither.
     *
     * One thread uses an object. A platform without processes (the web, a phone) refuses to start one.
     */
    class ChildProcess {
    public:
        [[nodiscard]] static std::expected<UniquePtr<ChildProcess>, String> Start(ChildProcessOptions options);

        ChildProcess(PassKey<ChildProcess>, ChildProcessOptions options, UniquePtr<Detail::IChildPipes> pipes);
        /// Ends a program that still runs and waits for it, at most about the kill grace
        ~ChildProcess();

        ChildProcess(const ChildProcess&) = delete;
        ChildProcess& operator=(const ChildProcess&) = delete;

        /**
         * @brief Moves into @p lines (cleared first) the lines of standard output (with `errorLines`, of both outputs) that arrived since the last call,
         * without their line ends.
         *
         * The answer is empty while the program runs, then its exit code (negative: the signal that ended it). No line follows the call that
         * answers a code. Never blocks on the program.
         */
        [[nodiscard]] Optional<int> Poll(Vector<String>& lines);

        /// The end of standard error so far
        [[nodiscard]] String GetErrorTail() const;

        /// Asks the program to end and kills it after the grace (on Windows it is killed at once). Returns at once: `Poll` tells the end
        void Terminate() {
            _terminate = true;
        }

    private:
        /// The body of the reading thread
        void Follow();

        /// The line of one output that has no end yet
        struct Partial {
            String text;
            bool dropping = false;
        };

        /// Cuts @p output, and @p errors when they are asked for, into lines, keeps the tail of @p errors and tells `onActivity` when there is something new
        void Take(StringView output, StringView errors);
        /// Queues the lines that end in @p chunk; whether there was one
        [[nodiscard]] bool CutLines(StringView chunk, Partial& partial);
        void Finish(int exitCode);

        ChildProcessOptions _options;
        UniquePtr<Detail::IChildPipes> _pipes;

        // The reading thread's own
        Partial _partialOutput;
        Partial _partialError;

        mutable Mutex _mutex{BE_LOCK_SITE("Child process output")};
        Vector<String> _lines;
        size_t _queuedBytes = 0;
        String _errorTail;
        Optional<int> _exitCode;

        std::atomic<bool> _terminate{false};
        Thread _thread;
    };

    /// What `ChildEnvironment` changes. Names and prefixes compare without case on Windows, exactly elsewhere
    struct ChildEnvironmentChanges {
        /// Names of variables the program does not inherit
        Span<const String> removedNames;
        /// Variables whose name starts with one of these are not inherited either
        Span<const String> removedPrefixes;
        /// Set over what is inherited: the inherited variable of the same name is dropped and the pair goes at the end
        Span<const Pair<String, String>> added;
        /// Appended to the `PATH` of this process, or made the whole `PATH` when there is none; empty: `PATH` stays
        StringView pathFolder;
    };

    /// The environment of this process with @p changes made to it, as `name=value` entries: what a program it starts is given
    [[nodiscard]] std::expected<Vector<String>, String> ChildEnvironment(const ChildEnvironmentChanges& changes = {});

    /**
     * @brief The folders a program is looked for in: the absolute entries of @p pathVariable, then the usual install folders under @p home and of
     * the system.
     *
     * An application started from a desktop has a `PATH` without the folders a person's own tools install into, hence the second half. A relative
     * entry is left out: it would run whatever the current folder holds.
     */
    [[nodiscard]] Vector<String> ProgramSearchFolders(StringView pathVariable, StringView home);

    /**
     * @brief The file that runs @p name: @p name itself when it has a folder, else the first of @p folders that holds it. Empty when there is no
     * such file or it may not be run. On Windows a name without an extension means the `.exe`.
     */
    [[nodiscard]] Optional<String> FindProgramIn(StringView name, const Vector<String>& folders);

    /// FindProgramIn over the `PATH` and the home folder of this process
    [[nodiscard]] Optional<String> FindProgram(StringView name);

    /**
     * @brief What a start has to be given to run @p name: `ChildProcess`, `RunTool`, the detached starts and the editor's own SDL starts ask it.
     *
     * On Windows a name with no folder and no drive becomes the absolute path of the file found in the folder of this program, System32, the Windows
     * folder or the folders of `FindProgram`: the order of the OS without the current folder, which may be a project from somebody else. Found
     * nowhere is an error that names the program. Elsewhere, and for a name with a folder or a drive, @p name as it is.
     */
    [[nodiscard]] std::expected<String, String> ResolveStartProgram(StringView name);

}  // namespace BECore
