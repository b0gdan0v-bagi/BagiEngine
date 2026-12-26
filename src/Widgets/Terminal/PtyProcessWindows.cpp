#include <SDL3/SDL_platform_defines.h>
#include <Widgets/Terminal/PtyProcess.h>

#if defined(SDL_PLATFORM_WINDOWS)

#include <BECore/File/Path.h>
#include <BECore/Utils/AsciiText.h>
#include <BECore/Utils/ChildProcess.h>
#include <BECore/Utils/WindowsProcessText.h>
#include <SDL3/SDL_error.h>
#include <SDL3/SDL_stdinc.h>
#include <SDL3/SDL_timer.h>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winternl.h>

namespace BECore {

    namespace {

        constexpr size_t kReadChunkBytes = 16 * 1024;
        /// The most one write to the input pipe takes: the piece is copied out of the queue, which `Write` may move meanwhile
        constexpr size_t kWriteChunkBytes = 16 * 1024;
        constexpr DWORD kPipeBytes = 64 * 1024;
        /// The console renders what a program wrote a moment after the write, so it is closed only once nothing has come for this long after the
        /// program ended
        constexpr uint64_t kSettleQuietMs = 100;
        /// The same wait at most, for a program it started that goes on writing
        constexpr uint64_t kSettleLimitMs = 1000;
        constexpr UINT kKilledExitCode = 1;
        /// The exit code when the end of the program could not be read
        constexpr int kLostExitCode = -1;
        constexpr uint16_t kMaxConsoleSide = 32767;
        constexpr uint32_t kRowsShift = 16;
        constexpr uint32_t kColsMask = 0xFFFF;
        /// The place of `ConsoleFlags` among the parameters of a 64-bit process, and its bit for "ignore Ctrl+C"
        constexpr size_t kConsoleFlagsOffset = 0x18;
        constexpr ULONG kIgnoresCtrlCFlag = 1;
        static_assert(sizeof(void*) == 8, "kConsoleFlagsOffset is the 64-bit layout");

        /// Whether this process ignores Ctrl+C. `SetConsoleCtrlHandler(nullptr, ...)` sets it and no call reads it back, so it is read where
        /// that call keeps it
        bool IgnoresCtrlC() {
            const auto* parameters = reinterpret_cast<const uint8_t*>(NtCurrentTeb()->ProcessEnvironmentBlock->ProcessParameters);
            ULONG flags = 0;
            SDL_memcpy(&flags, parameters + kConsoleFlagsOffset, sizeof(flags));
            return (flags & kIgnoresCtrlCFlag) != 0;
        }

        class Handle {
        public:
            Handle() = default;
            Handle(const Handle&) = delete;
            Handle& operator=(const Handle&) = delete;
            ~Handle() {
                Close();
            }

            void Reset(HANDLE handle) {
                Close();
                _handle = handle == INVALID_HANDLE_VALUE ? nullptr : handle;
            }
            void Close() {
                if (_handle != nullptr) {
                    CloseHandle(_handle);
                    _handle = nullptr;
                }
            }
            [[nodiscard]] HANDLE Get() const {
                return _handle;
            }

        private:
            HANDLE _handle = nullptr;
        };

        String LastErrorText() {
            return Format("error {}", static_cast<uint32_t>(GetLastError()));
        }

        /// A pipe whose end of this process is overlapped, so one thread can read, write and wait at once; the console takes only a plain handle,
        /// which an anonymous pipe cannot be paired with
        bool OpenPipe(bool outbound, Handle& own, Handle& consoles) {
            static std::atomic<uint32_t> counter{0};
            const String name = Format("\\\\.\\pipe\\bagi-pty-{}-{}", static_cast<uint32_t>(GetCurrentProcessId()), counter.fetch_add(1));
            const Vector<wchar_t> wide = WindowsProcessText::Wide(name);
            const DWORD direction = outbound ? PIPE_ACCESS_OUTBOUND : PIPE_ACCESS_INBOUND;
            own.Reset(CreateNamedPipeW(wide.data(), direction | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE, PIPE_TYPE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1, kPipeBytes,
                                       kPipeBytes, 0, nullptr));
            if (own.Get() == nullptr) {
                return false;
            }
            consoles.Reset(CreateFileW(wide.data(), outbound ? GENERIC_READ : GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
            return consoles.Get() != nullptr;
        }

        COORD MakeConsoleSize(uint16_t rows, uint16_t cols) {
            COORD size{};
            size.X = static_cast<SHORT>(std::clamp<uint16_t>(cols, 1, kMaxConsoleSide));
            size.Y = static_cast<SHORT>(std::clamp<uint16_t>(rows, 1, kMaxConsoleSide));
            return size;
        }

        bool IsVariable(StringView entry, StringView name) {
            return entry.size() > name.size() && entry[name.size()] == '=' && AsciiText::EqualsIgnoreCase(entry.substr(0, name.size()), name);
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
                const bool replaced = std::any_of(added.begin(), added.end(), [text](const Pair<String, String>& variable) { return IsVariable(text, variable.first); });
                const bool removed = std::any_of(removedPrefixes.begin(), removedPrefixes.end(), [text](const String& prefix) { return AsciiText::StartsWithIgnoreCase(text, prefix); });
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

        /// @p path as the system spells it: absolute, with backslashes, without the trailing dots and blanks that Windows ignores in a name
        Optional<Vector<wchar_t>> FullPath(StringView path) {
            const Vector<wchar_t> wide = WindowsProcessText::Wide(path);
            const DWORD size = GetFullPathNameW(wide.data(), 0, nullptr, nullptr);
            if (size == 0) {
                return std::nullopt;
            }
            Vector<wchar_t> full(size, L'\0');
            const DWORD written = GetFullPathNameW(wide.data(), size, full.data(), nullptr);
            if (written == 0 || written >= size) {
                return std::nullopt;
            }
            return full;
        }

        /// The file to start, resolved as `PtyOptions::arguments` says
        std::expected<Vector<wchar_t>, String> ResolveProgram(const String& name) {
            if (name.empty()) {
                return std::unexpected(String("no program to run"));
            }
            String path;
            if (name.find_first_of("/\\") != String::npos) {
                if (!PathIsAbsolute(name)) {
                    return std::unexpected(Format("cannot run {}: a program with a folder must be an absolute path", name));
                }
                path = name;
            } else if (const Optional<String> found = FindProgram(name)) {
                path = *found;
            } else {
                return std::unexpected(Format("cannot run {}: no such program", name));
            }
            // `x.cmd.` and `x.cmd ` name the file `x.cmd`
            StringView spelled(path);
            while (!spelled.empty() && (spelled.back() == '.' || spelled.back() == ' ')) {
                spelled.remove_suffix(1);
            }
            const StringView extension = PathExtension(spelled);
            if (AsciiText::EqualsIgnoreCase(extension, ".bat") || AsciiText::EqualsIgnoreCase(extension, ".cmd")) {
                // Windows runs these through cmd.exe, whose rules would read an argument as a command
                return std::unexpected(Format("cannot run {}: a batch file needs a shell; name the program it starts", path));
            }
            Optional<Vector<wchar_t>> full = FullPath(path);
            const DWORD attributes = full ? GetFileAttributesW(full->data()) : INVALID_FILE_ATTRIBUTES;
            if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
                return std::unexpected(Format("cannot run {}: not a program that may be run", path));
            }
            return std::move(*full);
        }

    }  // namespace

    struct PtyProcess::Console {
        Console() = default;
        Console(const Console&) = delete;
        Console& operator=(const Console&) = delete;
        ~Console() {
            // The read end first: before Windows 11 24H2 the close waits for the console to write its last frame
            output.Close();
            if (console != nullptr) {
                ClosePseudoConsole(console);
            }
        }

        /// The thread's once it runs; null after it began to close the console
        HPCON console = nullptr;
        Handle input;
        Handle output;
        Handle process;
        /// Holds the program and what it starts. It ends them only when told to
        Handle job;
        Handle wake;
        Handle readDone;
        Handle writeDone;
        /// What `Resize` asks for, rows over columns; 0: nothing
        std::atomic<uint32_t> wantedSize{0};
        OVERLAPPED reading{};
        OVERLAPPED writing{};
        char readChunk[kReadChunkBytes];
        char writeChunk[kWriteChunkBytes];
    };

    std::expected<UniquePtr<PtyProcess>, String> PtyProcess::Start(PtyOptions options) {
        if (options.arguments.empty()) {
            return std::unexpected(String("no program to run"));
        }
        if constexpr (!Thread::kAvailable) {
            return std::unexpected(String("no terminal in a build without threads"));
        }
        const String name = options.arguments.front();
        const auto program = ResolveProgram(name);
        if (!program) {
            return std::unexpected(program.error());
        }
        Optional<Vector<wchar_t>> folder;
        if (!options.workingDirectory.empty()) {
            folder = FullPath(options.workingDirectory);
            const DWORD attributes = folder ? GetFileAttributesW(folder->data()) : INVALID_FILE_ATTRIBUTES;
            if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_DIRECTORY) == 0) {
                return std::unexpected(Format("cannot run {}: {} is not a folder", name, options.workingDirectory));
            }
        }
        const auto environment = BuildEnvironment(options.environment, options.removedVariablePrefixes);
        if (!environment) {
            return std::unexpected(environment.error());
        }

        auto console = MakeUnique<Console>();
        console->wake.Reset(CreateEventW(nullptr, FALSE, FALSE, nullptr));
        console->readDone.Reset(CreateEventW(nullptr, TRUE, FALSE, nullptr));
        console->writeDone.Reset(CreateEventW(nullptr, TRUE, FALSE, nullptr));
        console->job.Reset(CreateJobObjectW(nullptr, nullptr));
        Handle consoleInput;
        Handle consoleOutput;
        if (console->wake.Get() == nullptr || console->readDone.Get() == nullptr || console->writeDone.Get() == nullptr || console->job.Get() == nullptr ||
            !OpenPipe(true, console->input, consoleInput) || !OpenPipe(false, console->output, consoleOutput)) {
            return std::unexpected(Format("could not open a terminal for {}: {}", name, LastErrorText()));
        }
        const HRESULT created = CreatePseudoConsole(MakeConsoleSize(options.rows, options.cols), consoleInput.Get(), consoleOutput.Get(), 0, &console->console);
        if (FAILED(created)) {
            console->console = nullptr;
            return std::unexpected(Format("could not open a terminal for {}: error {}", name, static_cast<uint32_t>(created)));
        }
        // The console holds duplicates; with these closed the output pipe breaks when the console ends
        consoleInput.Close();
        consoleOutput.Close();

        SIZE_T attributeBytes = 0;
        InitializeProcThreadAttributeList(nullptr, 1, 0, &attributeBytes);
        Vector<uint8_t> attributeStorage(attributeBytes);
        auto* attributes = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attributeStorage.data());
        if (!InitializeProcThreadAttributeList(attributes, 1, 0, &attributeBytes) ||
            !UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE, console->console, sizeof(console->console), nullptr, nullptr)) {
            return std::unexpected(Format("could not start {}: {}", name, LastErrorText()));
        }
        STARTUPINFOEXW startup{};
        startup.StartupInfo.cb = sizeof(startup);
        // No standard handles of this process: redirected ones (under a test runner, a launcher) would take the program's output past the console
        startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
        startup.lpAttributeList = attributes;

        String commandLine;
        for (const String& argument : options.arguments) {
            if (options.verbatimArguments && !commandLine.empty()) {
                commandLine.push_back(' ');
                commandLine.append(argument);
            } else {
                WindowsProcessText::AppendArgument(commandLine, argument);
            }
        }
        Vector<wchar_t> wideCommandLine = WindowsProcessText::Wide(commandLine);
        Vector<wchar_t> block = WindowsProcessText::EnvironmentBlock(*environment);
        PROCESS_INFORMATION information{};
        // A process may inherit "ignore Ctrl+C" from what launched it (a new process group, `start /b`), and its children inherit it in
        // turn: a program in a terminal of its own must hear its Ctrl+C. This process gets its setting back, or a Ctrl+C sent to a console
        // it shares with what launched it would end it from then on
        const bool ignoredCtrlC = IgnoresCtrlC();
        SetConsoleCtrlHandler(nullptr, FALSE);
        const BOOL started = CreateProcessW(program->data(), wideCommandLine.data(), nullptr, nullptr, FALSE, CREATE_SUSPENDED | CREATE_UNICODE_ENVIRONMENT | EXTENDED_STARTUPINFO_PRESENT,
                                            block.data(), folder ? folder->data() : nullptr, &startup.StartupInfo, &information);
        const DWORD error = started ? ERROR_SUCCESS : GetLastError();
        if (ignoredCtrlC) {
            SetConsoleCtrlHandler(nullptr, TRUE);
        }
        DeleteProcThreadAttributeList(attributes);
        if (!started) {
            return std::unexpected(Format("could not start {}: error {}", name, static_cast<uint32_t>(error)));
        }
        console->process.Reset(information.hProcess);
        // Suspended until it is in the job, so nothing it starts escapes it
        if (!AssignProcessToJobObject(console->job.Get(), information.hProcess)) {
            const String problem = Format("could not start {}: {}", name, LastErrorText());
            TerminateProcess(information.hProcess, kKilledExitCode);
            CloseHandle(information.hThread);
            return std::unexpected(problem);
        }
        ResumeThread(information.hThread);
        CloseHandle(information.hThread);

        auto pty = MakeUnique<PtyProcess>(PassKey<PtyProcess>{}, std::move(options), std::move(console), static_cast<int32_t>(information.dwProcessId));
        pty->_output.reserve(kPtyMaxBufferedOutputBytes);
        pty->_thread = Thread("Terminal PTY", [raw = pty.get()] { raw->Run(); });
        return pty;
    }

    PtyProcess::PtyProcess(PassKey<PtyProcess>, PtyOptions options, UniquePtr<Console> console, int32_t process) : _options(std::move(options)), _console(std::move(console)), _process(process) {}

    PtyProcess::~PtyProcess() {
        Terminate();
        if (_thread.joinable()) {
            _thread.join();
        }
    }

    void PtyProcess::WakeThread() const {
        SetEvent(_console->wake.Get());
    }

    void PtyProcess::Resize(uint16_t rows, uint16_t cols) {
        if (rows == 0 || cols == 0) {
            return;
        }
        // The thread resizes: it alone closes the console, and a call into a console that is busy must not stop the caller
        _console->wantedSize = (static_cast<uint32_t>(rows) << kRowsShift) | cols;
        WakeThread();
    }

    void PtyProcess::Run() {
        Console& console = *_console;
        // `ClosePseudoConsole` waits for the console's last output before Windows 11 24H2, so another thread calls it while this one reads
        Thread closer;
        Optional<uint64_t> endRequestedAt;
        Optional<uint64_t> exitedAt;
        uint64_t lastOutputAt = 0;
        DWORD exitCode = 0;
        bool lost = false;
        bool killed = false;
        // The output pipe broke, or its read end was closed: nothing more comes
        bool outputEnded = false;
        bool readPending = false;
        bool writePending = false;

        const auto closeConsole = [&]() {
            if (console.console != nullptr) {
                const HPCON handle = console.console;
                console.console = nullptr;
                closer = Thread("Terminal PTY close", [handle] { ClosePseudoConsole(handle); });
            }
        };

        const auto dropInput = [&](size_t count) {
            LockGuard lock(_mutex);
            _inputOffset = std::min(_inputOffset + count, _input.size());
            // What was taken goes once it is at least what is left: a queue that is never empty holds under twice its bound, and a byte
            // is moved at most once on average
            if (_inputOffset >= _input.size() - _inputOffset) {
                _input.erase(0, _inputOffset);
                _inputOffset = 0;
            }
        };

        for (;;) {
            // The end is noted before the reads, so what the program wrote before it is at the console by then
            if (!exitedAt) {
                const DWORD waited = WaitForSingleObject(console.process.Get(), 0);
                if (waited != WAIT_TIMEOUT) {
                    lost = waited != WAIT_OBJECT_0 || !GetExitCodeProcess(console.process.Get(), &exitCode);
                    exitedAt = SDL_GetTicks();
                }
            }
            if (_terminate && !endRequestedAt) {
                // The hang-up: every program on the console is told that it closes
                closeConsole();
                endRequestedAt = SDL_GetTicks();
            }
            if (endRequestedAt && !killed && (exitedAt || SDL_GetTicks() - *endRequestedAt >= _options.killGraceMs)) {
                TerminateJobObject(console.job.Get(), kKilledExitCode);
                killed = true;
            }
            if (const uint32_t size = console.wantedSize.exchange(0); size != 0 && console.console != nullptr) {
                ResizePseudoConsole(console.console, MakeConsoleSize(static_cast<uint16_t>(size >> kRowsShift), static_cast<uint16_t>(size & kColsMask)));
            }

            bool news = false;
            DWORD count = 0;
            if (readPending && WaitForSingleObject(console.readDone.Get(), 0) == WAIT_OBJECT_0) {
                readPending = false;
                if (GetOverlappedResult(console.output.Get(), &console.reading, &count, FALSE)) {
                    LockGuard lock(_mutex);
                    _output.append(console.readChunk, count);
                    lastOutputAt = SDL_GetTicks();
                    news = count > 0;
                } else {
                    outputEnded = true;
                }
            }
            if (writePending && WaitForSingleObject(console.writeDone.Get(), 0) == WAIT_OBJECT_0) {
                writePending = false;
                // A console that takes no more input never will: what is left is dropped
                dropInput(GetOverlappedResult(console.input.Get(), &console.writing, &count, FALSE) ? count : kPtyMaxQueuedInputBytes);
            }
            if (news && _options.onActivity) {
                _options.onActivity();
            }

            size_t room = 0;
            {
                LockGuard lock(_mutex);
                room = kPtyMaxBufferedOutputBytes - _output.size();
                _readPaused = room == 0;
            }
            if (!outputEnded && !readPending) {
                if (room > 0) {
                    console.reading = {};
                    console.reading.hEvent = console.readDone.Get();
                    ResetEvent(console.readDone.Get());
                    if (ReadFile(console.output.Get(), console.readChunk, static_cast<DWORD>(std::min(room, kReadChunkBytes)), nullptr, &console.reading) || GetLastError() == ERROR_IO_PENDING) {
                        readPending = true;
                    } else {
                        outputEnded = true;
                    }
                } else if (endRequestedAt) {
                    // Nobody will take the rest, and the console cannot end while it waits to write it
                    console.output.Close();
                    outputEnded = true;
                }
            }
            if (!outputEnded && !exitedAt && !writePending) {
                size_t piece = 0;
                {
                    LockGuard lock(_mutex);
                    piece = std::min(_input.size() - _inputOffset, kWriteChunkBytes);
                    std::memcpy(console.writeChunk, _input.data() + _inputOffset, piece);
                }
                if (piece > 0) {
                    console.writing = {};
                    console.writing.hEvent = console.writeDone.Get();
                    ResetEvent(console.writeDone.Get());
                    if (WriteFile(console.input.Get(), console.writeChunk, static_cast<DWORD>(piece), nullptr, &console.writing) || GetLastError() == ERROR_IO_PENDING) {
                        writePending = true;
                    } else {
                        dropInput(kPtyMaxQueuedInputBytes);
                    }
                }
            }

            if (exitedAt && outputEnded) {
                break;
            }

            uint64_t timeout = INFINITE;
            const uint64_t now = SDL_GetTicks();
            if (endRequestedAt && !killed) {
                const uint64_t waited = now - *endRequestedAt;
                timeout = waited < _options.killGraceMs ? _options.killGraceMs - waited : 0;
            }
            // The console stays open after its program: it is closed, which breaks the pipe, once its output has settled. While the buffer is
            // full nothing is read, so nothing says it has
            if (exitedAt && console.console != nullptr && readPending) {
                const uint64_t quiet = now - std::max(lastOutputAt, *exitedAt);
                if (quiet >= kSettleQuietMs || now - *exitedAt >= kSettleLimitMs) {
                    closeConsole();
                } else {
                    timeout = std::min(timeout, kSettleQuietMs - quiet);
                }
            }

            HANDLE watched[4] = {console.wake.Get()};
            DWORD watchedCount = 1;
            if (readPending) {
                watched[watchedCount++] = console.readDone.Get();
            }
            if (writePending) {
                watched[watchedCount++] = console.writeDone.Get();
            }
            if (!exitedAt) {
                watched[watchedCount++] = console.process.Get();
            }
            WaitForMultipleObjects(watchedCount, watched, FALSE, static_cast<DWORD>(timeout));
        }

        // The system writes into the structure of a pending call until the call has ended
        if (writePending) {
            DWORD count = 0;
            CancelIoEx(console.input.Get(), &console.writing);
            GetOverlappedResult(console.input.Get(), &console.writing, &count, TRUE);
        }
        closeConsole();
        if (closer.joinable()) {
            closer.join();
        }

        {
            LockGuard lock(_mutex);
            _exitCode = lost ? kLostExitCode : static_cast<int>(exitCode);
            _finished = true;
        }
        if (_options.onActivity) {
            _options.onActivity();
        }
    }

}  // namespace BECore

#endif
