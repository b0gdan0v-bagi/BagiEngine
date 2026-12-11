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

    }  // namespace

    std::expected<ToolResult, String> RunTool(Span<const StringView> argv, const ToolRunLimits& limits) {
        if (argv.empty() || argv.front().empty()) {
            return std::unexpected(String("no program to run"));
        }
        const String program(argv.front());
        if constexpr (!kHasProcesses) {
            return std::unexpected(Format("cannot run {}: this platform has no processes", program));
        }

        // StringView has no terminating zero, and SDL wants a C array
        Vector<String> arguments;
        arguments.reserve(argv.size());
        for (const StringView argument : argv) {
            arguments.emplace_back(argument);
        }
        Vector<const char*> pointers;
        pointers.reserve(arguments.size() + 1);
        for (const String& argument : arguments) {
            pointers.push_back(argument.c_str());
        }
        pointers.push_back(nullptr);

        const SDL_PropertiesID props = SDL_CreateProperties();
        SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, pointers.data());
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
