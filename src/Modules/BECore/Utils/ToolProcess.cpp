#include "ToolProcess.h"

#include <BECore/File/File.h>
#include <SDL3/SDL_iostream.h>
#include <SDL3/SDL_platform_defines.h>
#include <SDL3/SDL_process.h>
#include <SDL3/SDL_stdinc.h>
#include <SDL3/SDL_timer.h>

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
            SDL_Delay(kPollIntervalMs);
        }
        SDL_DestroyProcess(process);
        return ToolResult{exitCode, std::move(output.text), std::move(errors.text)};
    }

    std::expected<void, String> StartDetachedProgram(Span<const String> argv) {
        const StringView program = argv.empty() ? StringView() : StringView(argv.front());
        if (auto possible = CheckCanStart(program); !possible) {
            return possible;
        }
        CArguments arguments(argv);
        const SDL_PropertiesID props = SDL_CreateProperties();
        SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, arguments.Data());
        SDL_SetBooleanProperty(props, SDL_PROP_PROCESS_CREATE_BACKGROUND_BOOLEAN, true);
        SDL_Process* process = SDL_CreateProcessWithProperties(props);
        const String problem = process == nullptr ? Format("could not start {}: {}", program, SDL_GetError()) : String();
        SDL_DestroyProperties(props);
        if (process == nullptr) {
            return std::unexpected(problem);
        }
        SDL_DestroyProcess(process);
        return {};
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
