#pragma once

#include <BECore/Threading/Mutex.h>
#include <BECore/Threading/Thread.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <BECore/Utils/PassKey.h>
#include <SDL3/SDL_platform_defines.h>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <expected>

namespace BECore {

    /// What the program has written and the main thread has not taken yet; past this the thread stops reading and the program waits on its full tty
    inline constexpr size_t kPtyMaxBufferedOutputBytes = 256 * 1024;

    /// What `Write` has queued and the terminal has not taken yet; past this `Write` refuses. A terminal in line mode takes input past its line limit
    /// and drops it, so what a program leaves unread does not always stay here
    inline constexpr size_t kPtyMaxQueuedInputBytes = 4 * 1024 * 1024;

    /// The time between the hang-up and the kill, by default
    inline constexpr uint32_t kDefaultPtyKillGraceMs = 3000;

    struct PtyOptions {
        /// The program and its arguments, as they reach it. A name without a folder is looked up on `PATH` and the usual install folders; a
        /// path with a folder must be absolute (the program starts after the change of folder, so a relative one would mean another file).
        /// Windows: the arguments are quoted for the C runtime of the program, and a batch file is refused (`cmd.exe` reads them by other rules)
        Vector<String> arguments;
        /// Windows only: the arguments after the first are joined as they are, with no quoting. For `cmd.exe`, which reads its line by rules of
        /// its own; the caller answers for every byte of it
        bool verbatimArguments = false;
        /// The folder the program starts in; empty: the one of this process. Must exist
        String workingDirectory;
        /// Variables added to the inherited environment; one that is inherited too is replaced. Windows compares variable names without case
        Vector<Pair<String, String>> environment;
        /// An inherited `NAME=value` entry that starts with one of these is not passed on: `NAME=` drops one variable, `PREFIX_` a family
        Vector<String> removedVariablePrefixes;
        uint16_t rows = 24;
        uint16_t cols = 80;
        uint32_t killGraceMs = kDefaultPtyKillGraceMs;
        /// Called when there is something for `Drain` or `GetExitCode`. On the thread of the object, so it must be safe there (waking a sleeping loop)
        MoveOnlyFunction<void()> onActivity;
    };

    /**
     * @brief A program in a pseudo-terminal: its own controlling terminal, its own session, the window size of the caller's choice.
     *
     * No ImGui and no terminal emulation: bytes in, bytes out (`TerminalScreen` reads them). A thread of the object reads the program's output
     * into a bounded buffer and writes what `Write` queued, so no call here ever waits for the program. POSIX with PTYs (macOS, Linux) and
     * Windows (a pseudo console, ConPTY) can start one; elsewhere `Start` is an error that says so.
     *
     * One thread (the main thread) uses an object, except `onActivity`, which runs on the thread of the object.
     */
    class PtyProcess {
#if defined(SDL_PLATFORM_WINDOWS)
        /// The pseudo console and the handles around it (PtyProcessWindows.cpp)
        struct Console;
#endif

    public:
        /// Whether this platform can start a program in a pseudo-terminal at all (macOS, Linux, Windows): what turns the chats on
        [[nodiscard]] static bool IsAvailable();

        [[nodiscard]] static std::expected<UniquePtr<PtyProcess>, String> Start(PtyOptions options);

#if defined(SDL_PLATFORM_WINDOWS)
        PtyProcess(PassKey<PtyProcess>, PtyOptions options, UniquePtr<Console> console, int32_t process);
#else
        PtyProcess(PassKey<PtyProcess>, PtyOptions options, int master, int wakeRead, int wakeWrite, int32_t process);
#endif
        /// Hangs the program up and reaps it, at most about the kill grace
        ~PtyProcess();

        PtyProcess(const PtyProcess&) = delete;
        PtyProcess& operator=(const PtyProcess&) = delete;

        /// Queues @p bytes for the program. False, with nothing queued, when they do not fit in what is left of `kPtyMaxQueuedInputBytes` or the
        /// program is gone. Never blocks
        bool Write(StringView bytes);

        /**
         * @brief Hands over, in order, the bytes the program has written, at most @p maxBytes; returns how many.
         *
         * @p consume is called at most once, without a lock, and its view is valid for the call only.
         */
        size_t Drain(FunctionRef<void(StringView)> consume, size_t maxBytes);

        /// What the input queue holds in memory, what the terminal has taken and is not yet dropped included (a test reads it to see the bound)
        [[nodiscard]] size_t GetHeldInputBytes() const;

        /// What `Drain` would hand over now (a test reads it to see the back-pressure)
        [[nodiscard]] size_t GetBufferedOutputBytes() const;

        /// The window size; the kernel sends SIGWINCH to the foreground process group (Windows: the console tells the program). Ignored once the
        /// program is gone
        void Resize(uint16_t rows, uint16_t cols);

        /**
         * @brief The exit code (negative: the signal that ended the program) once it has ended and `Drain` has handed over all its output.
         *
         * Windows has no signals: it is the code of the process as `int`, so a negative one is an `NTSTATUS`.
         *
         * Reported only after the last byte, so a consumer that drains and then asks never loses the end of the output.
         */
        [[nodiscard]] Optional<int> GetExitCode() const;

        /// The process id; a test uses it to see that nothing is left behind
        [[nodiscard]] int32_t GetProcessId() const {
            return _process;
        }

        /// Hangs the program up (SIGHUP to its groups; Windows: the pseudo console closes) and kills it after the grace. Returns at once;
        /// `GetExitCode` tells the end. Windows ends what the program started too, which an exit of its own leaves running
        void Terminate();

    private:
        /// The body of the thread of the object
        void Run();
        /// Makes the thread look at its state now
        void WakeThread() const;

        PtyOptions _options;
#if defined(SDL_PLATFORM_WINDOWS)
        UniquePtr<Console> _console;
#else
        int _master = -1;
        int _wakeRead = -1;
        int _wakeWrite = -1;
#endif
        int32_t _process = -1;

        mutable Mutex _mutex{BE_LOCK_SITE("Pty process")};
        String _output;
        String _input;
        size_t _inputOffset = 0;
        Optional<int> _exitCode;
        bool _finished = false;
        /// The thread stopped reading because `_output` is full: the next `Drain` wakes it
        bool _readPaused = false;

        /// Main thread only: what `Drain` took out of `_output`, handed to the consumer without the lock
        String _drained;

        std::atomic<bool> _terminate{false};
        Thread _thread;
    };

}  // namespace BECore
