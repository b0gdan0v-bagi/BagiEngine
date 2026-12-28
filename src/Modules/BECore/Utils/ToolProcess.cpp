#include "ToolProcess.h"

#include <BECore/File/File.h>
#include <BECore/Utils/ChildProcess.h>
#include <BECore/Utils/ScopeGuard.h>
#include <SDL3/SDL_iostream.h>
#include <SDL3/SDL_platform_defines.h>
#include <SDL3/SDL_process.h>
#include <SDL3/SDL_stdinc.h>
#include <SDL3/SDL_timer.h>

#if defined(SDL_PLATFORM_WINDOWS)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace BECore {

    namespace {

        constexpr uint32_t kPollIntervalMs = 2;
        constexpr size_t kReadChunkBytes = 16 * 1024;
        constexpr StringView kVersionArgument = "-version";
        constexpr const char* kVulkanSdkVariable = "VULKAN_SDK";

#if defined(SDL_PLATFORM_EMSCRIPTEN) || defined(SDL_PLATFORM_ANDROID) || defined(SDL_PLATFORM_IOS)
        constexpr bool kHasProcesses = false;
#else
        constexpr bool kHasProcesses = true;
#endif

        bool IsCancelled(const ToolRunLimits& limits) {
            return limits.cancel != nullptr && limits.cancel->load();
        }

#if !defined(SDL_PLATFORM_WINDOWS)
        /// One output of the tool: bytes are appended until the stream ends or the limit is crossed
        struct Pipe {
            SDL_IOStream* stream = nullptr;
            bool open = true;
            String text;
        };

        /// Reads what is there without waiting; false when the text went past @p maxBytes
        bool Drain(Pipe& pipe, size_t maxBytes) {
            if (!pipe.open || pipe.stream == nullptr) {
                return true;
            }
            char chunk[kReadChunkBytes];
            while (true) {
                const size_t count = SDL_ReadIO(pipe.stream, chunk, sizeof(chunk));
                if (count > 0) {
                    pipe.text.append(chunk, count);
                    if (pipe.text.size() > maxBytes) {
                        return false;
                    }
                    continue;
                }
                // Nothing now: NOT_READY waits for the tool, anything else ends the stream
                if (SDL_GetIOStatus(pipe.stream) != SDL_IO_STATUS_NOT_READY) {
                    pipe.open = false;
                }
                return true;
            }
        }

        void Stop(SDL_Process* process) {
            SDL_KillProcess(process, true);
            SDL_WaitProcess(process, true, nullptr);
        }

#else
        // SDL starts a process with no way to ask for CREATE_NO_WINDOW, so a console tool started from a WIN32 executable (no console of its own:
        // the apps, a test started by a background task) gets a console window of its own, which flashes on the desktop for every shader probe.
        // Windows therefore has its own start, with the same contract: no shell, no standard input, both outputs polled, the same limits

        constexpr DWORD kNoInheritFlags = 0;
        constexpr UINT kStoppedExitCode = 1;

        /// A handle closed with its owner
        class OwnedHandle {
        public:
            OwnedHandle() = default;
            explicit OwnedHandle(HANDLE handle) : _handle(handle) {}
            OwnedHandle(const OwnedHandle&) = delete;
            OwnedHandle& operator=(const OwnedHandle&) = delete;
            ~OwnedHandle() {
                Reset();
            }

            HANDLE Get() const {
                return _handle;
            }
            HANDLE* Out() {
                Reset();
                return &_handle;
            }
            void Reset() {
                if (_handle != nullptr && _handle != INVALID_HANDLE_VALUE) {
                    CloseHandle(_handle);
                }
                _handle = nullptr;
            }

        private:
            HANDLE _handle = nullptr;
        };

        /// The read end of one output of the tool
        struct HandlePipe {
            OwnedHandle read;
            bool open = true;
            String text;
        };

        /// Reads what is there without waiting; false when the text went past @p maxBytes. A broken pipe is the end of the output
        bool Drain(HandlePipe& pipe, size_t maxBytes) {
            char chunk[kReadChunkBytes];
            while (pipe.open) {
                DWORD available = 0;
                if (PeekNamedPipe(pipe.read.Get(), nullptr, 0, nullptr, &available, nullptr) == FALSE) {
                    pipe.open = false;
                    break;
                }
                if (available == 0) {
                    break;
                }
                DWORD count = 0;
                const DWORD wanted = available < sizeof(chunk) ? available : static_cast<DWORD>(sizeof(chunk));
                if (ReadFile(pipe.read.Get(), chunk, wanted, &count, nullptr) == FALSE || count == 0) {
                    pipe.open = false;
                    break;
                }
                pipe.text.append(chunk, count);
                if (pipe.text.size() > maxBytes) {
                    return false;
                }
            }
            return true;
        }

        /// One argument as the C runtime's parser reads it back (CommandLineToArgvW): quoted when it has a blank or a quote or is empty, a quote
        /// escaped, and backslashes doubled only before a quote
        void AppendArgument(String& line, StringView argument) {
            if (!line.empty()) {
                line.push_back(' ');
            }
            if (!argument.empty() && argument.find_first_of(" \t\n\v\"") == StringView::npos) {
                line.append(argument.data(), argument.size());
                return;
            }
            line.push_back('"');
            size_t backslashes = 0;
            for (const char character : argument) {
                if (character == '\\') {
                    ++backslashes;
                    continue;
                }
                const size_t written = character == '"' ? backslashes * 2 + 1 : backslashes;
                line.append(written, '\\');
                backslashes = 0;
                line.push_back(character);
            }
            line.append(backslashes * 2, '\\');
            line.push_back('"');
        }

        /// UTF-16 with a terminating zero; CreateProcessW may write into its command line, so the buffer is not const
        Vector<wchar_t> Widen(StringView text) {
            const int length = text.empty() ? 0 : MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
            Vector<wchar_t> wide(static_cast<size_t>(length) + 1, L'\0');
            if (length > 0) {
                MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), wide.data(), length);
            }
            return wide;
        }

        void Stop(HANDLE process) {
            TerminateProcess(process, kStoppedExitCode);
            WaitForSingleObject(process, INFINITE);
        }

        std::expected<ToolResult, String> RunWindowsTool(Span<const StringView> argv, const String& program, const ToolRunLimits& limits) {
            String line;
            for (const StringView argument : argv) {
                AppendArgument(line, argument);
            }
            Vector<wchar_t> commandLine = Widen(line);

            SECURITY_ATTRIBUTES inherit{};
            inherit.nLength = sizeof(inherit);
            inherit.bInheritHandle = TRUE;
            HandlePipe output;
            HandlePipe errors;
            OwnedHandle outputWrite;
            OwnedHandle errorsWrite;
            if (CreatePipe(output.read.Out(), outputWrite.Out(), &inherit, 0) == FALSE || CreatePipe(errors.read.Out(), errorsWrite.Out(), &inherit, 0) == FALSE) {
                return std::unexpected(Format("could not start {}: no pipe (Windows error {})", program, GetLastError()));
            }
            SetHandleInformation(output.read.Get(), HANDLE_FLAG_INHERIT, kNoInheritFlags);
            SetHandleInformation(errors.read.Get(), HANDLE_FLAG_INHERIT, kNoInheritFlags);
            OwnedHandle input(CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &inherit, OPEN_EXISTING, 0, nullptr));
            if (input.Get() == INVALID_HANDLE_VALUE) {
                return std::unexpected(Format("could not start {}: no NUL input (Windows error {})", program, GetLastError()));
            }

            // Only these three handles reach the tool: a pipe of another tool started by another thread at the same moment would otherwise
            // be inherited too and stay open as long as this tool runs
            HANDLE inherited[] = {input.Get(), outputWrite.Get(), errorsWrite.Get()};
            SIZE_T attributeBytes = 0;
            InitializeProcThreadAttributeList(nullptr, 1, 0, &attributeBytes);
            Vector<char> attributeBuffer(attributeBytes);
            auto* attributes = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attributeBuffer.data());
            if (InitializeProcThreadAttributeList(attributes, 1, 0, &attributeBytes) == FALSE) {
                return std::unexpected(Format("could not start {}: Windows error {}", program, GetLastError()));
            }
            const ScopeGuard attributesGuard([attributes] { DeleteProcThreadAttributeList(attributes); });
            if (UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherited, sizeof(inherited), nullptr, nullptr) == FALSE) {
                return std::unexpected(Format("could not start {}: Windows error {}", program, GetLastError()));
            }

            STARTUPINFOEXW startup{};
            startup.StartupInfo.cb = sizeof(startup);
            startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
            startup.StartupInfo.hStdInput = input.Get();
            startup.StartupInfo.hStdOutput = outputWrite.Get();
            startup.StartupInfo.hStdError = errorsWrite.Get();
            startup.lpAttributeList = attributes;

            PROCESS_INFORMATION started{};
            const DWORD flags = CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT;
            if (CreateProcessW(nullptr, commandLine.data(), nullptr, nullptr, TRUE, flags, nullptr, nullptr, &startup.StartupInfo, &started) == FALSE) {
                return std::unexpected(Format("could not start {}: Windows error {}", program, GetLastError()));
            }
            const OwnedHandle process(started.hProcess);
            CloseHandle(started.hThread);
            // The tool holds its own copies: ours closed, the pipes break when the tool (and whatever it started with them) ends
            outputWrite.Reset();
            errorsWrite.Reset();
            input.Reset();

            const uint64_t start = SDL_GetTicks();
            while (true) {
                // The exit is noted before the read, so everything the tool wrote before it ended is in the pipes by then
                const bool exited = WaitForSingleObject(process.Get(), kPollIntervalMs) == WAIT_OBJECT_0;
                if (!Drain(output, limits.maxOutputBytes) || !Drain(errors, limits.maxOutputBytes)) {
                    Stop(process.Get());
                    return std::unexpected(Format("{} wrote more than {} bytes and was stopped", program, limits.maxOutputBytes));
                }
                if (exited) {
                    break;
                }
                if (SDL_GetTicks() - start > limits.timeoutMs) {
                    Stop(process.Get());
                    return std::unexpected(Format("{} did not end in {} ms and was stopped", program, limits.timeoutMs));
                }
                if (IsCancelled(limits)) {
                    Stop(process.Get());
                    return std::unexpected(Format("{} was cancelled and stopped", program));
                }
            }
            DWORD exitCode = 0;
            GetExitCodeProcess(process.Get(), &exitCode);
            return ToolResult{static_cast<int>(exitCode), std::move(output.text), std::move(errors.text)};
        }
#endif

        /// The null-terminated copies of an argument list: StringView has no terminating zero, and SDL wants a C array
        class CArguments {
        public:
            template <typename TText>
            explicit CArguments(Span<const TText> argv) {
                _texts.reserve(argv.size());
                for (const TText& argument : argv) {
                    _texts.emplace_back(argument);
                }
                _pointers.reserve(_texts.size() + 1);
                for (const String& text : _texts) {
                    _pointers.push_back(text.c_str());
                }
                _pointers.push_back(nullptr);
            }

            const char** Data() {
                return _pointers.data();
            }

        private:
            Vector<String> _texts;
            Vector<const char*> _pointers;
        };

        /// Why @p program cannot be started, whatever it is
        std::expected<void, String> CheckCanStart(StringView program) {
            if (program.empty()) {
                return std::unexpected(String("no program to run"));
            }
            if constexpr (!kHasProcesses) {
                return std::unexpected(Format("cannot run {}: this platform has no processes", program));
            }
            return {};
        }

    }  // namespace

    std::expected<ToolResult, String> RunTool(Span<const StringView> argv, const ToolRunLimits& limits) {
        const String program(argv.empty() ? StringView() : argv.front());
        if (const auto possible = CheckCanStart(program); !possible) {
            return std::unexpected(possible.error());
        }
#if defined(SDL_PLATFORM_WINDOWS)
        const auto file = ResolveStartProgram(program);
        if (!file) {
            return std::unexpected(file.error());
        }
        Vector<StringView> resolved(argv.begin(), argv.end());
        resolved.front() = *file;
        return RunWindowsTool({resolved.data(), resolved.size()}, program, limits);
#else
        CArguments arguments(argv);

        const SDL_PropertiesID props = SDL_CreateProperties();
        SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, arguments.Data());
        SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_APP);
        SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDERR_NUMBER, SDL_PROCESS_STDIO_APP);
        SDL_Process* process = SDL_CreateProcessWithProperties(props);
        SDL_DestroyProperties(props);
        if (process == nullptr) {
            return std::unexpected(Format("could not start {}: {}", program, SDL_GetError()));
        }

        Pipe output;
        Pipe errors;
        output.stream = SDL_GetProcessOutput(process);
        errors.stream = static_cast<SDL_IOStream*>(SDL_GetPointerProperty(SDL_GetProcessProperties(process), SDL_PROP_PROCESS_STDERR_POINTER, nullptr));

        const uint64_t start = SDL_GetTicks();
        int exitCode = 0;
        while (true) {
            // The exit is noted before the read, so everything the tool wrote before it ended is in the pipes by then. A grandchild that keeps a pipe
            // open past the exit is not waited for
            const bool exited = SDL_WaitProcess(process, false, &exitCode);
            if (!Drain(output, limits.maxOutputBytes) || !Drain(errors, limits.maxOutputBytes)) {
                Stop(process);
                SDL_DestroyProcess(process);
                return std::unexpected(Format("{} wrote more than {} bytes and was stopped", program, limits.maxOutputBytes));
            }
            if (exited) {
                break;
            }
            if (SDL_GetTicks() - start > limits.timeoutMs) {
                Stop(process);
                SDL_DestroyProcess(process);
                return std::unexpected(Format("{} did not end in {} ms and was stopped", program, limits.timeoutMs));
            }
            if (IsCancelled(limits)) {
                Stop(process);
                SDL_DestroyProcess(process);
                return std::unexpected(Format("{} was cancelled and stopped", program));
            }
            SDL_Delay(kPollIntervalMs);
        }
        SDL_DestroyProcess(process);
        return ToolResult{exitCode, std::move(output.text), std::move(errors.text)};
#endif
    }

    std::expected<void, String> StartDetachedProgram(Span<const String> argv) {
        return StartDetachedProgramWith(argv, {});
    }

    std::expected<void, String> StartDetachedProgramWith(Span<const String> argv, Span<const EnvironmentVariable> variables) {
        const StringView program = argv.empty() ? StringView() : StringView(argv.front());
        if (auto possible = CheckCanStart(program); !possible) {
            return possible;
        }
        const auto file = ResolveStartProgram(program);
        if (!file) {
            return std::unexpected(file.error());
        }
        CArguments arguments(argv);
        arguments.Data()[0] = file->c_str();
        const SDL_PropertiesID props = SDL_CreateProperties();
        SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, arguments.Data());
        SDL_SetBooleanProperty(props, SDL_PROP_PROCESS_CREATE_BACKGROUND_BOOLEAN, true);
        SDL_Environment* environment = nullptr;
        if (!variables.empty()) {
            environment = SDL_CreateEnvironment(true);
            for (const EnvironmentVariable& variable : variables) {
                SDL_SetEnvironmentVariable(environment, variable.name.c_str(), variable.value.c_str(), true);
            }
            SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ENVIRONMENT_POINTER, environment);
        }
        SDL_Process* process = SDL_CreateProcessWithProperties(props);
        const String problem = process == nullptr ? Format("could not start {}: {}", program, SDL_GetError()) : String();
        SDL_DestroyProperties(props);
        SDL_DestroyEnvironment(environment);
        if (process == nullptr) {
            return std::unexpected(problem);
        }
        SDL_DestroyProcess(process);
        return {};
    }

    Optional<String> TakeEnvironmentVariable(const char* name) {
        const char* const value = SDL_getenv_unsafe(name);
        if (value == nullptr) {
            return std::nullopt;
        }
        String taken(value);
        // Takes it out of SDL's own copy of the environment too, which SDL_CreateProcess hands to a program
        SDL_unsetenv_unsafe(name);
        return taken;
    }

    Optional<String> FindShaderTool(StringView name) {
        if (!kHasProcesses || name.empty()) {
            return std::nullopt;
        }
        Vector<String> candidates;
        if (const char* sdk = SDL_getenv(kVulkanSdkVariable); sdk != nullptr && sdk[0] != '\0') {
#if defined(SDL_PLATFORM_WINDOWS)
            const Path candidate = Path(StringView(sdk)) / "Bin" / Format("{}.exe", name);
#else
            const Path candidate = Path(StringView(sdk)) / "bin" / name;
#endif
            if (const auto info = GetFileInfo(candidate.View()); info && info->kind == FileKind::File) {
                candidates.emplace_back(candidate.View());
            }
        }
        candidates.emplace_back(name);
        for (const String& candidate : candidates) {
            const StringView command[] = {candidate, kVersionArgument};
            if (RunTool(command)) {
                return candidate;
            }
        }
        return std::nullopt;
    }

}  // namespace BECore
