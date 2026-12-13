#include <BECore/Utils/ChildProcessPipes.h>
#include <SDL3/SDL_platform_defines.h>

#if defined(SDL_PLATFORM_WINDOWS)

#include <BECore/File/Path.h>
#include <BECore/Utils/AsciiText.h>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace BECore::Detail {

    namespace {

        constexpr DWORD kReadChunkBytes = 16 * 1024;
        /// Chunks of one output taken in one call, so a program that writes without a pause does not keep the reader inside
        constexpr uint32_t kMaxChunksPerRead = 64;
        constexpr UINT kKilledExitCode = 1;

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

        Vector<wchar_t> Wide(StringView text) {
            const int size = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
            Vector<wchar_t> wide(static_cast<size_t>(size) + 1, L'\0');
            MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), wide.data(), size);
            return wide;
        }

        /// One argument as the C runtime of the program splits it back: backslashes count only in front of a quote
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
            for (const char letter : argument) {
                if (letter == '\\') {
                    ++backslashes;
                    continue;
                }
                line.append(letter == '"' ? backslashes * 2 + 1 : backslashes, '\\');
                backslashes = 0;
                line.push_back(letter);
            }
            line.append(backslashes * 2, '\\');
            line.push_back('"');
        }

        bool OpenPipe(Handle& readEnd, Handle& writeEnd) {
            SECURITY_ATTRIBUTES inherited{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
            HANDLE read = nullptr;
            HANDLE write = nullptr;
            if (!CreatePipe(&read, &write, &inherited, 0)) {
                return false;
            }
            SetHandleInformation(read, HANDLE_FLAG_INHERIT, 0);
            readEnd.Reset(read);
            writeEnd.Reset(write);
            return true;
        }

        void Drain(Handle& pipe, String& text) {
            char chunk[kReadChunkBytes];
            for (uint32_t i = 0; i < kMaxChunksPerRead && pipe.Get() != nullptr; ++i) {
                DWORD available = 0;
                if (!PeekNamedPipe(pipe.Get(), nullptr, 0, nullptr, &available, nullptr)) {
                    pipe.Close();
                    return;
                }
                if (available == 0) {
                    return;
                }
                DWORD count = 0;
                if (!ReadFile(pipe.Get(), chunk, std::min(available, kReadChunkBytes), &count, nullptr)) {
                    pipe.Close();
                    return;
                }
                text.append(chunk, count);
            }
        }

        class WindowsChildPipes final : public IChildPipes {
        public:
            Handle output;
            Handle errors;
            Handle process;
            /// Holds the program and what it starts, and ends them when it closes
            Handle job;

            void Read(String& outputText, String& errorText, bool takeOutput, uint32_t waitMs) override {
                const size_t before = outputText.size() + errorText.size();
                if (takeOutput) {
                    Drain(output, outputText);
                }
                Drain(errors, errorText);
                if (outputText.size() + errorText.size() == before && waitMs > 0) {
                    // A pipe cannot be waited on: wait for the end of the program and look again after
                    WaitForSingleObject(process.Get(), waitMs);
                }
            }

            Optional<int> Exited() override {
                if (!_exitCode && WaitForSingleObject(process.Get(), 0) == WAIT_OBJECT_0) {
                    DWORD code = 0;
                    GetExitCodeProcess(process.Get(), &code);
                    _exitCode = static_cast<int>(code);
                }
                return _exitCode;
            }

            void Signal(ChildSignal) override {
                // A program with no window and no console of its own cannot be asked: it is ended
                TerminateJobObject(job.Get(), kKilledExitCode);
            }

        private:
            Optional<int> _exitCode;
        };

    }  // namespace

    std::expected<UniquePtr<IChildPipes>, String> SpawnChild(const Vector<String>& arguments, const String& workingDirectory, const Vector<String>& environment) {
        const String& program = arguments.front();
        const StringView extension = PathExtension(program);
        if (AsciiText::EqualsIgnoreCase(extension, ".bat") || AsciiText::EqualsIgnoreCase(extension, ".cmd")) {
            // Windows runs these through cmd.exe, whose rules would read an argument as a command
            return std::unexpected(Format("cannot run {}: a batch file needs a shell; name the program it starts", program));
        }

        auto pipes = MakeUnique<WindowsChildPipes>();
        Handle outputEnd;
        Handle errorEnd;
        Handle input;
        SECURITY_ATTRIBUTES inherited{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
        input.Reset(CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &inherited, OPEN_EXISTING, 0, nullptr));
        pipes->job.Reset(CreateJobObjectW(nullptr, nullptr));
        if (input.Get() == nullptr || pipes->job.Get() == nullptr || !OpenPipe(pipes->output, outputEnd) || !OpenPipe(pipes->errors, errorEnd)) {
            return std::unexpected(Format("could not start {}: error {}", program, static_cast<uint32_t>(GetLastError())));
        }
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(pipes->job.Get(), JobObjectExtendedLimitInformation, &limits, sizeof(limits));

        String commandLine;
        for (const String& argument : arguments) {
            AppendArgument(commandLine, argument);
        }
        Vector<wchar_t> wideCommandLine = Wide(commandLine);
        Vector<wchar_t> block;
        for (const String& variable : environment) {
            const Vector<wchar_t> wide = Wide(variable);
            block.insert(block.end(), wide.begin(), wide.end());
        }
        block.push_back(L'\0');
        const Vector<wchar_t> folder = Wide(workingDirectory);

        // The list keeps every other inheritable handle of this process out of the program
        HANDLE handles[] = {input.Get(), outputEnd.Get(), errorEnd.Get()};
        SIZE_T attributeBytes = 0;
        InitializeProcThreadAttributeList(nullptr, 1, 0, &attributeBytes);
        Vector<uint8_t> attributeStorage(attributeBytes);
        auto* attributes = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attributeStorage.data());
        if (!InitializeProcThreadAttributeList(attributes, 1, 0, &attributeBytes) ||
            !UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, handles, sizeof(handles), nullptr, nullptr)) {
            return std::unexpected(Format("could not start {}: error {}", program, static_cast<uint32_t>(GetLastError())));
        }
        STARTUPINFOEXW startup{};
        startup.StartupInfo.cb = sizeof(startup);
        startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
        startup.StartupInfo.hStdInput = input.Get();
        startup.StartupInfo.hStdOutput = outputEnd.Get();
        startup.StartupInfo.hStdError = errorEnd.Get();
        startup.lpAttributeList = attributes;

        PROCESS_INFORMATION information{};
        const BOOL started = CreateProcessW(nullptr, wideCommandLine.data(), nullptr, nullptr, TRUE, CREATE_SUSPENDED | CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT | EXTENDED_STARTUPINFO_PRESENT,
                                            block.data(), workingDirectory.empty() ? nullptr : folder.data(), &startup.StartupInfo, &information);
        const DWORD error = started ? ERROR_SUCCESS : GetLastError();
        DeleteProcThreadAttributeList(attributes);
        if (!started) {
            return std::unexpected(Format("could not start {}: error {}", program, static_cast<uint32_t>(error)));
        }
        // Suspended until it is in the job, so nothing it starts escapes it
        AssignProcessToJobObject(pipes->job.Get(), information.hProcess);
        ResumeThread(information.hThread);
        CloseHandle(information.hThread);
        pipes->process.Reset(information.hProcess);
        return UniquePtr<IChildPipes>(std::move(pipes));
    }

    bool IsRunnableFile(const String&) {
        return true;
    }

}  // namespace BECore::Detail

#endif
