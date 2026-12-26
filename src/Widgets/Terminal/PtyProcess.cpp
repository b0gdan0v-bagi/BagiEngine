#include "PtyProcess.h"

#include <BECore/Utils/ChildProcess.h>
#include <SDL3/SDL_platform_defines.h>
#include <SDL3/SDL_stdinc.h>
#include <SDL3/SDL_timer.h>

#if defined(SDL_PLATFORM_APPLE) || defined(SDL_PLATFORM_LINUX)
#define BE_PTY_AVAILABLE 1
#else
#define BE_PTY_AVAILABLE 0
#endif

#if BE_PTY_AVAILABLE

#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>
#if defined(SDL_PLATFORM_APPLE)
#include <util.h>
#else
#include <pty.h>
#endif

namespace BECore {

    namespace {

        constexpr size_t kReadChunkBytes = 16 * 1024;
        /// The most one write to the master takes: each piece is copied out of the queue under the lock, so this bounds how long `Write` waits for it
        constexpr size_t kWriteChunkBytes = 16 * 1024;
        static_assert(kWriteChunkBytes <= kReadChunkBytes, "a piece to write is copied into the buffer of the reads");
        /// How often the thread looks whether the program ended while nothing else wakes it: a program that closed its terminal but still runs, or a
        /// grandchild that keeps the slave open after the program ended, gives the master no hang-up
        constexpr int kExitPollMs = 100;
        /// The same while the end is awaited (after a hang-up or a request to end)
        constexpr int kEndingPollMs = 10;
        constexpr int kWaitForever = -1;
        /// The exit code when the end of the program could not be read
        constexpr int kLostExitCode = -1;
        /// The exit code `_exit` of the child gives when the program could not be started
        constexpr int kExecFailedCode = 127;
        /// Descriptors looked at for one the program must not inherit
        constexpr int kScannedDescriptors = 4096;
        constexpr int kWakeByte = 1;

        class Descriptor {
        public:
            Descriptor() = default;
            Descriptor(const Descriptor&) = delete;
            Descriptor& operator=(const Descriptor&) = delete;
            ~Descriptor() {
                Close();
            }

            void Reset(int descriptor) {
                Close();
                _descriptor = descriptor;
            }
            [[nodiscard]] int Release() {
                const int descriptor = _descriptor;
                _descriptor = -1;
                return descriptor;
            }
            void Close() {
                if (_descriptor >= 0) {
                    ::close(_descriptor);
                    _descriptor = -1;
                }
            }
            [[nodiscard]] int Get() const {
                return _descriptor;
            }

        private:
            int _descriptor = -1;
        };

        /// Close on exec, so no other program this process starts keeps the descriptor open; not blocking, so the thread is never stuck in it
        void SetCloseOnExecAndNonBlocking(int descriptor) {
            ::fcntl(descriptor, F_SETFD, FD_CLOEXEC);
            ::fcntl(descriptor, F_SETFL, ::fcntl(descriptor, F_GETFL) | O_NONBLOCK);
        }

        winsize MakeWindowSize(uint16_t rows, uint16_t cols) {
            winsize size{};
            size.ws_row = rows;
            size.ws_col = cols;
            return size;
        }

        Optional<StringView> VariableValue(StringView entry, StringView name) {
            if (entry.size() <= name.size() || entry[name.size()] != '=' || entry.substr(0, name.size()) != name) {
                return std::nullopt;
            }
            return entry.substr(name.size() + 1);
        }

        /// `NAME=value` entries of this process's environment without those @p removedPrefixes start, with @p added over them
        std::expected<Vector<String>, String> BuildEnvironment(const Vector<Pair<String, String>>& added, const Vector<String>& removedPrefixes) {
            SDL_Environment* own = SDL_CreateEnvironment(true);
            char** variables = own != nullptr ? SDL_GetEnvironmentVariables(own) : nullptr;
            if (variables == nullptr) {
                const String error = Format("cannot read the environment: {}", SDL_GetError());
                SDL_DestroyEnvironment(own);
                return std::unexpected(error);
            }
            Vector<String> environment;
            for (char** entry = variables; *entry != nullptr; ++entry) {
                const StringView text(*entry);
                const bool replaced = std::any_of(added.begin(), added.end(), [text](const Pair<String, String>& variable) { return VariableValue(text, variable.first).has_value(); });
                const bool removed = std::any_of(removedPrefixes.begin(), removedPrefixes.end(), [text](const String& prefix) { return text.starts_with(StringView(prefix)); });
                if (!replaced && !removed) {
                    environment.emplace_back(text);
                }
            }
            SDL_free(variables);
            SDL_DestroyEnvironment(own);
            for (const Pair<String, String>& variable : added) {
                environment.push_back(Format("{}={}", variable.first, variable.second));
            }
            return environment;
        }

        Vector<char*> Pointers(const Vector<String>& texts) {
            Vector<char*> pointers;
            pointers.reserve(texts.size() + 1);
            for (const String& text : texts) {
                // execve reads the strings and never writes them
                pointers.push_back(const_cast<char*>(text.c_str()));
            }
            pointers.push_back(nullptr);
            return pointers;
        }

        bool IsDirectory(const String& path) {
            struct stat info{};
            return ::stat(path.c_str(), &info) == 0 && S_ISDIR(info.st_mode);
        }

        bool IsRunnableRegularFile(const String& path) {
            struct stat info{};
            return ::stat(path.c_str(), &info) == 0 && S_ISREG(info.st_mode) && ::access(path.c_str(), X_OK) == 0;
        }

        /// The program as an absolute path, resolved here because the child may not search (it must not allocate)
        std::expected<String, String> ResolveProgram(const String& name) {
            if (name.empty()) {
                return std::unexpected(String("no program to run"));
            }
            String path;
            if (name.find('/') != String::npos) {
                if (name.front() != '/') {
                    return std::unexpected(Format("cannot run {}: a program with a folder must be an absolute path", name));
                }
                path = name;
            } else if (const Optional<String> found = FindProgram(name)) {
                path = *found;
            } else {
                return std::unexpected(Format("cannot run {}: no such program", name));
            }
            if (!IsRunnableRegularFile(path)) {
                return std::unexpected(Format("cannot run {}: not a program that may be run", path));
            }
            return path;
        }

        /// Descriptors without close-on-exec, which the program would inherit. Found before the fork because the child may not do more than call
        /// async-signal-safe functions
        Vector<int> InheritableDescriptors() {
            Vector<int> found;
            const int limit = std::min<int>(::getdtablesize(), kScannedDescriptors);
            for (int descriptor = STDERR_FILENO + 1; descriptor < limit; ++descriptor) {
                if (const int flags = ::fcntl(descriptor, F_GETFD); flags >= 0 && (flags & FD_CLOEXEC) == 0) {
                    found.push_back(descriptor);
                }
            }
            return found;
        }

        void ResetSignalsInChild() {
            // An ignored signal stays ignored through exec (SDL ignores SIGPIPE), and a handler of this process cannot run in the program
            struct sigaction action{};
            action.sa_handler = SIG_DFL;
            sigemptyset(&action.sa_mask);
            for (const int signal : {SIGPIPE, SIGHUP, SIGINT, SIGQUIT, SIGTERM, SIGWINCH, SIGCHLD, SIGTSTP, SIGTTIN, SIGTTOU, SIGALRM, SIGUSR1, SIGUSR2}) {
                ::sigaction(signal, &action, nullptr);
            }
            sigset_t none;
            sigemptyset(&none);
            ::pthread_sigmask(SIG_SETMASK, &none, nullptr);
        }

        /// The exit code of a status `waitpid` gave: the code, or the negative signal
        int ExitCodeOf(int status) {
            return WIFEXITED(status) ? WEXITSTATUS(status) : -WTERMSIG(status);
        }

    }  // namespace

    std::expected<UniquePtr<PtyProcess>, String> PtyProcess::Start(PtyOptions options) {
        if (options.arguments.empty()) {
            return std::unexpected(String("no program to run"));
        }
        if constexpr (!Thread::kAvailable) {
            return std::unexpected(String("no terminal in a build without threads"));
        }
        const auto program = ResolveProgram(options.arguments.front());
        if (!program) {
            return std::unexpected(program.error());
        }
        if (!options.workingDirectory.empty() && !IsDirectory(options.workingDirectory)) {
            return std::unexpected(Format("cannot run {}: {} is not a folder", options.arguments.front(), options.workingDirectory));
        }
        const auto environment = BuildEnvironment(options.environment, options.removedVariablePrefixes);
        if (!environment) {
            return std::unexpected(environment.error());
        }

        // Everything the child needs is made before the fork: a thread of this process may hold the allocator's lock at the moment of the fork
        const Vector<char*> argumentPointers = Pointers(options.arguments);
        const Vector<char*> environmentPointers = Pointers(*environment);
        const Vector<int> inherited = InheritableDescriptors();
        const char* const programPath = program->c_str();
        const char* const folder = options.workingDirectory.empty() ? nullptr : options.workingDirectory.c_str();
        winsize size = MakeWindowSize(options.rows, options.cols);

        int ends[2] = {-1, -1};
        if (::pipe(ends) != 0) {
            return std::unexpected(Format("could not start {}: {}", options.arguments.front(), StringView(std::strerror(errno))));
        }
        Descriptor wakeRead;
        Descriptor wakeWrite;
        wakeRead.Reset(ends[0]);
        wakeWrite.Reset(ends[1]);
        SetCloseOnExecAndNonBlocking(wakeRead.Get());
        SetCloseOnExecAndNonBlocking(wakeWrite.Get());

        // The child starts with every signal blocked and unblocks them after it reset the handlers it copied from this process: a hang-up sent
        // at once (a panel closed as it opened) is delivered by the default action and never runs a handler of the editor in the child
        sigset_t allSignals;
        sigset_t previousMask;
        sigfillset(&allSignals);
        ::pthread_sigmask(SIG_BLOCK, &allSignals, &previousMask);
        int master = -1;
        const pid_t process = ::forkpty(&master, nullptr, nullptr, &size);
        if (process != 0) {
            ::pthread_sigmask(SIG_SETMASK, &previousMask, nullptr);
        }
        if (process < 0) {
            return std::unexpected(Format("could not open a terminal for {}: {}", options.arguments.front(), StringView(std::strerror(errno))));
        }
        if (process == 0) {
            // The child of a process with other threads: only calls that are safe in a signal handler from here to the exec
            if (folder != nullptr && ::chdir(folder) != 0) {
                ::_exit(kExecFailedCode);
            }
            ResetSignalsInChild();
            for (const int descriptor : inherited) {
                ::close(descriptor);
            }
            ::execve(programPath, argumentPointers.data(), environmentPointers.data());
            ::_exit(kExecFailedCode);
        }

        Descriptor masterEnd;
        masterEnd.Reset(master);
        SetCloseOnExecAndNonBlocking(master);

        auto pty = MakeUnique<PtyProcess>(PassKey<PtyProcess>{}, std::move(options), masterEnd.Release(), wakeRead.Release(), wakeWrite.Release(), static_cast<int32_t>(process));
        pty->_output.reserve(kPtyMaxBufferedOutputBytes);
        pty->_thread = Thread("Terminal PTY", [raw = pty.get()] { raw->Run(); });
        return pty;
    }

    PtyProcess::PtyProcess(PassKey<PtyProcess>, PtyOptions options, int master, int wakeRead, int wakeWrite, int32_t process)
        : _options(std::move(options)), _master(master), _wakeRead(wakeRead), _wakeWrite(wakeWrite), _process(process) {}

    PtyProcess::~PtyProcess() {
        Terminate();
        if (_thread.joinable()) {
            _thread.join();
        }
        // Closing the master is the last hang-up: the kernel signals what still holds the terminal
        for (const int descriptor : {_master, _wakeRead, _wakeWrite}) {
            if (descriptor >= 0) {
                ::close(descriptor);
            }
        }
    }

    void PtyProcess::WakeThread() const {
        const char byte = static_cast<char>(kWakeByte);
        // A full pipe already holds a wake the thread has not seen
        [[maybe_unused]] const ssize_t written = ::write(_wakeWrite, &byte, 1);
    }

    void PtyProcess::Resize(uint16_t rows, uint16_t cols) {
        const winsize size = MakeWindowSize(rows, cols);
        ::ioctl(_master, TIOCSWINSZ, &size);
    }

    void PtyProcess::Run() {
        Optional<uint64_t> endRequestedAt;
        bool killed = false;
        bool reaped = false;
        bool lost = false;
        int status = 0;
        // The master hung up (the program closed its terminal or ended): all it wrote has been read
        bool hungUp = false;
        short masterEvents = 0;
        char chunk[kReadChunkBytes];

        // Reads what the master holds, up to the room in the buffer; true when it ended (the end of the stream or an error)
        const auto readMaster = [&]() {
            bool news = false;
            bool ended = false;
            for (;;) {
                size_t room = 0;
                {
                    LockGuard lock(_mutex);
                    room = kPtyMaxBufferedOutputBytes - _output.size();
                }
                if (room == 0) {
                    break;
                }
                const ssize_t count = ::read(_master, chunk, std::min(room, sizeof(chunk)));
                if (count > 0) {
                    LockGuard lock(_mutex);
                    _output.append(chunk, static_cast<size_t>(count));
                    news = true;
                } else if (count < 0 && errno == EINTR) {
                    continue;
                } else {
                    // 0 is the end on macOS, EIO on Linux; EAGAIN only means nothing is there yet
                    ended = count == 0 || (errno != EAGAIN && errno != EWOULDBLOCK);
                    break;
                }
            }
            if (news && _options.onActivity) {
                _options.onActivity();
            }
            return ended;
        };

        // Writes the queue until the terminal takes no more. Without the lock, so from a copy: `Write` appends meanwhile and may move `_input`
        const auto writeMaster = [&]() {
            for (;;) {
                size_t count = 0;
                {
                    LockGuard lock(_mutex);
                    count = std::min(_input.size() - _inputOffset, kWriteChunkBytes);
                    std::memcpy(chunk, _input.data() + _inputOffset, count);
                }
                if (count == 0) {
                    break;
                }
                const ssize_t written = ::write(_master, chunk, count);
                if (written < 0 && errno == EINTR) {
                    continue;
                }
                // Read before the lock is taken, which may change `errno`
                const bool gone = written < 0 && errno != EAGAIN && errno != EWOULDBLOCK;
                {
                    LockGuard lock(_mutex);
                    if (written > 0) {
                        _inputOffset += static_cast<size_t>(written);
                    } else if (gone) {
                        // The terminal is gone: what is left can never be read
                        _inputOffset = _input.size();
                    }
                    // What was taken goes once it is at least what is left: a queue that is never empty holds under twice its bound, and a byte
                    // is moved at most once on average
                    if (_inputOffset >= _input.size() - _inputOffset) {
                        _input.erase(0, _inputOffset);
                        _inputOffset = 0;
                    }
                }
                if (written <= 0) {
                    break;
                }
            }
        };

        const auto signalGroups = [&](int signal) {
            // The program itself too: its group exists only after the child made its own session, which may be later than this call
            ::kill(_process, signal);
            // The group of the program, and the one that has the terminal now (a shell puts its jobs in groups of their own)
            ::kill(-_process, signal);
            const pid_t foreground = ::tcgetpgrp(_master);
            if (foreground > 0 && foreground != _process) {
                ::kill(-foreground, signal);
            }
        };

        for (;;) {
            if (_terminate && !endRequestedAt) {
                if (!reaped) {
                    signalGroups(SIGHUP);
                    // A stopped program does not see a signal until it is continued
                    signalGroups(SIGCONT);
                }
                endRequestedAt = SDL_GetTicks();
            }
            if (endRequestedAt && !reaped && !killed && SDL_GetTicks() - *endRequestedAt >= _options.killGraceMs) {
                signalGroups(SIGKILL);
                killed = true;
            }
            // The end is noted before the read, so everything the program wrote before it is in the master when it is read
            if (!reaped) {
                const pid_t done = ::waitpid(_process, &status, WNOHANG);
                if (done == _process) {
                    reaped = true;
                } else if (done < 0 && errno != EINTR) {
                    reaped = true;
                    lost = true;
                }
            }
            bool full = false;
            if (!hungUp && (reaped || (masterEvents & (POLLIN | POLLHUP | POLLERR)) != 0)) {
                hungUp = readMaster();
            }
            if (reaped) {
                // After the end nothing new comes, so a read that ended or found nothing is the last
                {
                    LockGuard lock(_mutex);
                    full = _output.size() >= kPtyMaxBufferedOutputBytes;
                }
                if (hungUp || !full || endRequestedAt) {
                    break;
                }
            } else if ((masterEvents & POLLOUT) != 0 && !hungUp) {
                writeMaster();
            }

            bool wantRead = false;
            bool wantWrite = false;
            {
                LockGuard lock(_mutex);
                const bool room = _output.size() < kPtyMaxBufferedOutputBytes;
                wantRead = !hungUp && room;
                wantWrite = !hungUp && !reaped && _inputOffset < _input.size();
                _readPaused = !room;
            }
            pollfd watched[2] = {{_wakeRead, POLLIN, 0}, {-1, 0, 0}};
            if (!reaped && (wantRead || wantWrite)) {
                watched[1] = {_master, static_cast<short>((wantRead ? POLLIN : 0) | (wantWrite ? POLLOUT : 0)), 0};
            }
            const int timeout = reaped ? kWaitForever : ((hungUp || endRequestedAt) ? kEndingPollMs : kExitPollMs);
            ::poll(watched, 2, timeout);
            masterEvents = watched[1].revents;
            if ((watched[0].revents & POLLIN) != 0) {
                char drained[64];
                while (::read(_wakeRead, drained, sizeof(drained)) > 0) {
                }
            }
        }

        {
            LockGuard lock(_mutex);
            _exitCode = lost ? kLostExitCode : ExitCodeOf(status);
            _finished = true;
        }
        if (_options.onActivity) {
            _options.onActivity();
        }
    }

#else  // BE_PTY_AVAILABLE

namespace BECore {

#if !defined(SDL_PLATFORM_WINDOWS)

    std::expected<UniquePtr<PtyProcess>, String> PtyProcess::Start(PtyOptions) {
        return std::unexpected(String("no terminal on this platform"));
    }

    PtyProcess::PtyProcess(PassKey<PtyProcess>, PtyOptions options, int master, int wakeRead, int wakeWrite, int32_t process)
        : _options(std::move(options)), _master(master), _wakeRead(wakeRead), _wakeWrite(wakeWrite), _process(process) {}

    PtyProcess::~PtyProcess() = default;

    void PtyProcess::WakeThread() const {}

    void PtyProcess::Resize(uint16_t, uint16_t) {}

    void PtyProcess::Run() {}

#endif  // !SDL_PLATFORM_WINDOWS, whose half is PtyProcessWindows.cpp

#endif  // BE_PTY_AVAILABLE

    bool PtyProcess::Write(StringView bytes) {
        {
            LockGuard lock(_mutex);
            if (_finished || _input.size() - _inputOffset + bytes.size() > kPtyMaxQueuedInputBytes) {
                return false;
            }
            _input.append(bytes.data(), bytes.size());
        }
        WakeThread();
        return true;
    }

    size_t PtyProcess::Drain(FunctionRef<void(StringView)> consume, size_t maxBytes) {
        bool wake = false;
        {
            LockGuard lock(_mutex);
            const size_t count = std::min(_output.size(), maxBytes);
            if (count == 0) {
                return 0;
            }
            _drained.assign(_output.data(), count);
            _output.erase(0, count);
            wake = _readPaused;
        }
        if (wake) {
            WakeThread();
        }
        consume(_drained);
        return _drained.size();
    }

    size_t PtyProcess::GetHeldInputBytes() const {
        LockGuard lock(_mutex);
        return _input.size();
    }

    size_t PtyProcess::GetBufferedOutputBytes() const {
        LockGuard lock(_mutex);
        return _output.size();
    }

    Optional<int> PtyProcess::GetExitCode() const {
        LockGuard lock(_mutex);
        if (_finished && _output.empty()) {
            return _exitCode;
        }
        return std::nullopt;
    }

    void PtyProcess::Terminate() {
        _terminate = true;
        WakeThread();
    }

}  // namespace BECore

namespace BECore {

    bool PtyProcess::IsAvailable() {
#if defined(SDL_PLATFORM_WINDOWS)
        return true;
#else
        return BE_PTY_AVAILABLE != 0;
#endif
    }

}  // namespace BECore
