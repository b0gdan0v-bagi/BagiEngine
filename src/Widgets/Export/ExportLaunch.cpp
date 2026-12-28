#include "ExportLaunch.h"

#include <BECore/File/FileStream.h>
#include <BECore/Utils/ChildProcess.h>
#include <SDL3/SDL_error.h>
#include <SDL3/SDL_iostream.h>
#include <SDL3/SDL_process.h>
#include <SDL3/SDL_properties.h>
#include <SDL3/SDL_timer.h>
#include <Widgets/Export/Device/ExportDeviceRun.h>
#include <Widgets/Export/ExportAndroid.h>
#include <Widgets/Export/ExportApp.h>
#include <Widgets/Export/ExportWeb.h>
#include <Widgets/Export/Upload/ExportUpload.h>
#if BE_WITH_REMOTE_CONTROL
#include <RemoteControl/PageServer.h>
#endif

namespace BECore {

    namespace {

        /// A line of the script's standard input that gives the export up (`--cancel-on-stdin-close`)
        constexpr StringView kCancelLine = "cancel\n";
#if defined(_WIN32)
        constexpr StringView kExecutableSuffix = ".exe";
#endif

        bool IsFile(StringView path) {
            const auto info = GetFileInfo(path);
            return info && info->kind == FileKind::File;
        }

        /// The null-ended argument array SDL takes; it points into @p arguments
        Vector<const char*> ArgumentPointers(Span<const String> arguments) {
            Vector<const char*> pointers;
            pointers.reserve(arguments.size() + 1);
            for (const String& argument : arguments) {
                pointers.push_back(argument.c_str());
            }
            pointers.push_back(nullptr);
            return pointers;
        }

        class SdlExportProcess final : public IExportProcess {
        public:
            SdlExportProcess(SDL_Process* process, uint64_t killGraceMs) : _process(process), _killGraceMs(killGraceMs) {}

            ~SdlExportProcess() override {
                Cancel();
                // Destroying the handle does not stop the child: the closed input is what makes the script end its build and itself
                SDL_DestroyProcess(_process);
            }

            SdlExportProcess(const SdlExportProcess&) = delete;
            SdlExportProcess& operator=(const SdlExportProcess&) = delete;

            Optional<int> Poll() override {
                if (_exitCode) {
                    return _exitCode;
                }
                int code = 0;
                if (SDL_WaitProcess(_process, false, &code)) {
                    _exitCode = code;
                } else if (_cancelledAtMs && !_killed && SDL_GetTicks() - *_cancelledAtMs >= _killGraceMs) {
                    _killed = SDL_KillProcess(_process, true);
                }
                return _exitCode;
            }

            void Cancel() override {
                if (_exitCode || _cancelledAtMs) {
                    return;
                }
                _cancelledAtMs = SDL_GetTicks();
                if (SDL_IOStream* input = SDL_GetProcessInput(_process)) {
                    // The end of the input says the same, so a write that fails loses nothing
                    SDL_WriteIO(input, kCancelLine.data(), kCancelLine.size());
                    SDL_CloseIO(input);
                }
            }

        private:
            SDL_Process* _process = nullptr;
            uint64_t _killGraceMs = 0;
            Optional<uint64_t> _cancelledAtMs;
            Optional<int> _exitCode;
            bool _killed = false;
        };

        /// What runs a planned export of a package, or a run on a device, to its exit code; @p report is for `IExportProcess::GetReport`
        using ThreadedWork = MoveOnlyFunction<int(File& log, const std::atomic<bool>& cancel, String& report)>;

        /// Work of the editor's own on a thread of its own
        class ThreadedExportProcess final : public IExportProcess {
        public:
            ThreadedExportProcess(const char* name, ThreadedWork run, File log) : _run(std::move(run)), _log(std::move(log)) {
                _thread = Thread(name, [this] { Run(); });
            }

            ~ThreadedExportProcess() override {
                Cancel();
                // Waited for: a detached thread could outlive the services it uses
                if (_thread.joinable()) {
                    _thread.join();
                }
            }

            ThreadedExportProcess(const ThreadedExportProcess&) = delete;
            ThreadedExportProcess& operator=(const ThreadedExportProcess&) = delete;

            Optional<int> Poll() override {
                const int code = _exitCode.load(std::memory_order_acquire);
                if (code == kStillRunning) {
                    return {};
                }
                return code;
            }

            void Cancel() override {
                _cancel.store(true);
            }

            StringView GetReport() const override {
                // The thread writes it until it stores the exit code
                return _exitCode.load(std::memory_order_acquire) == kStillRunning ? StringView() : StringView(_report);
            }

        private:
            /// No exit code of the export is negative
            static constexpr int kStillRunning = -1;

            void Run() {
                const int code = _run(_log, _cancel, _report);
                // Every line was flushed as it was written, so a close that fails loses nothing
                static_cast<void>(_log.Close());
                // Last: who reads the code reads the whole log after it
                _exitCode.store(code, std::memory_order_release);
            }

            ThreadedWork _run;
            File _log;
            String _report;
            std::atomic<bool> _cancel{false};
            std::atomic<int> _exitCode{kStillRunning};
            Thread _thread;
        };

#if BE_WITH_REMOTE_CONTROL
        /// The server of a page folder as a process: it runs while the server listens
        class PageServerProcess final : public IExportProcess {
        public:
            /// Listens on a free port of this machine; the line of the address, or of why there is none
            [[nodiscard]] String Listen(StringView folder) {
                const auto port = _server.Start(folder, 0);
                if (!port) {
                    _exitCode = 1;
                    return Format("== export failed: {}\n", port.error().message);
                }
                return Format("== serve: http://127.0.0.1:{}/\n", *port);
            }

            Optional<int> Poll() override {
                return _exitCode;
            }

            void Cancel() override {
                if (!_exitCode) {
                    _server.Stop();
                    _exitCode = kExportExitCancelled;
                }
            }

        private:
            PageServer _server;
            Optional<int> _exitCode;
        };
#endif

        class SdlExportLauncher final : public IExportLauncher {
        public:
            SdlExportLauncher(uint64_t killGraceMs, ExportStoredRunner runTool) : _runTool(std::move(runTool)), _killGraceMs(killGraceMs) {
                if (!_runTool) {
                    _runTool = [](Span<const StringView> argv, const ToolRunLimits& limits) { return RunTool(argv, limits); };
                }
            }

            std::expected<UniquePtr<IExportProcess>, String> StartPackageExport(const ExportAppRequest& request, StringView log) override {
                if (request.platform == ExportPlatform::Web) {
                    auto page = PlanExportWeb(request);
                    if (!page) {
                        return std::unexpected(std::move(page.error()));
                    }
                    return StartOnThread(
                        kPackageThread, [this, plan = std::move(*page)](File& file, const std::atomic<bool>& cancel, String&) { return RunExportWeb(plan, file, _runTool, cancel); }, log);
                }
                if (request.platform == ExportPlatform::Android) {
                    auto apk = PlanExportAndroid(request);
                    if (!apk) {
                        return std::unexpected(std::move(apk.error()));
                    }
                    return StartOnThread(
                        kPackageThread, [this, plan = std::move(*apk)](File& file, const std::atomic<bool>& cancel, String&) { return RunExportAndroid(plan, file, _runTool, cancel); }, log);
                }
                auto app = PlanExportApp(request);
                if (!app) {
                    return std::unexpected(std::move(app.error()));
                }
                return StartOnThread(kPackageThread, [this, plan = std::move(*app)](File& file, const std::atomic<bool>& cancel, String&) { return RunExportApp(plan, file, _runTool, cancel); }, log);
            }

            std::expected<UniquePtr<IExportProcess>, String> Start(Span<const String> arguments, StringView log) override {
                if (arguments.empty()) {
                    return std::unexpected(String("nothing to start"));
                }
                const auto program = ResolveStartProgram(arguments[0]);
                if (!program) {
                    return std::unexpected(program.error());
                }
                // A file and not a pipe: nobody reads while the panel is closed, and a full pipe would stop the build
                SDL_IOStream* output = OpenFileStream(log, FileMode::Write);
                if (output == nullptr) {
                    return std::unexpected(Format("cannot write the log '{}': {}", log, SDL_GetError()));
                }
                Vector<const char*> argv = ArgumentPointers(arguments);
                argv.front() = program->c_str();
                const SDL_PropertiesID props = SDL_CreateProperties();
                SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, argv.data());
                SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDIN_NUMBER, SDL_PROCESS_STDIO_APP);
                SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_REDIRECT);
                SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_STDOUT_POINTER, output);
                SDL_SetBooleanProperty(props, SDL_PROP_PROCESS_CREATE_STDERR_TO_STDOUT_BOOLEAN, true);
                // Not a background process: SDL then knows neither its exit code nor, on macOS, its pid
                SDL_Process* process = SDL_CreateProcessWithProperties(props);
                const String problem = process == nullptr ? Format("could not start {}: {}", arguments[0], SDL_GetError()) : String();
                SDL_DestroyProperties(props);
                SDL_CloseIO(output);  // the child has its own handle of the file
                if (process == nullptr) {
                    return std::unexpected(problem);
                }
                return UniquePtr<IExportProcess>(MakeUnique<SdlExportProcess>(process, _killGraceMs));
            }

            std::expected<UniquePtr<IExportProcess>, String> StartPageServer(StringView folder, StringView log) override {
#if BE_WITH_REMOTE_CONTROL
                auto file = File::Open(log, FileMode::Write);
                if (!file) {
                    return std::unexpected(std::move(file.error()));
                }
                auto server = MakeUnique<PageServerProcess>();
                const String line = server->Listen(folder);
                if (const auto written = file->Write(line); !written) {
                    return std::unexpected(written.error());
                }
                if (const auto closed = file->Close(); !closed) {
                    return std::unexpected(closed.error());
                }
                return UniquePtr<IExportProcess>(std::move(server));
#else
                static_cast<void>(folder);
                static_cast<void>(log);
                return std::unexpected(String("this build has no server to try the page with"));
#endif
            }

            std::expected<UniquePtr<IExportProcess>, String> StartUpload(Span<const String> arguments, StringView log) override {
                // Destroying a send waits for its end, so never as long as a build is given
                return StartExportUpload(arguments, log, static_cast<uint32_t>(std::min<uint64_t>(_killGraceMs, kDefaultChildKillGraceMs)));
            }

            std::expected<UniquePtr<IExportProcess>, String> StartDeviceList(StringView adb, StringView log) override {
                return StartOnThread(
                    kDeviceThread,
                    [this, program = String(adb.data(), adb.size())](File& file, const std::atomic<bool>& cancel, String& report) {
                        return RunExportDeviceList(program, file, _runTool, cancel, report);
                    },
                    log);
            }

            std::expected<UniquePtr<IExportProcess>, String> StartDeviceRun(const ExportDeviceRunRequest& request, StringView log) override {
                return StartOnThread(
                    kDeviceThread, [this, run = request](File& file, const std::atomic<bool>& cancel, String& report) { return RunExportDevice(run, file, _runTool, cancel, report); }, log);
            }

            std::expected<void, String> StartDetached(Span<const String> arguments) override {
                return StartDetachedProgram(arguments);
            }

        private:
            static constexpr const char* kPackageThread = "ExportPackage";
            static constexpr const char* kDeviceThread = "ExportDevice";

            static std::expected<UniquePtr<IExportProcess>, String> StartOnThread(const char* name, ThreadedWork run, StringView log) {
                if constexpr (!Thread::kAvailable) {
                    return std::unexpected(String("this build has no thread to export on"));
                }
                auto file = File::Open(log, FileMode::Write);
                if (!file) {
                    return std::unexpected(std::move(file.error()));
                }
                return UniquePtr<IExportProcess>(MakeUnique<ThreadedExportProcess>(name, std::move(run), std::move(*file)));
            }

            ExportStoredRunner _runTool;
            uint64_t _killGraceMs = 0;
        };

        Vector<String> ScriptCommand(StringView python, StringView script, StringView command) {
            Vector<String> arguments;
            arguments.emplace_back(python.data(), python.size());
            arguments.emplace_back(script.data(), script.size());
            arguments.emplace_back(command.data(), command.size());
            return arguments;
        }

    }  // namespace

    Vector<String> BuildExportLaunch(StringView python, StringView script, const ExportRequest& request) {
        Vector<String> arguments = ScriptCommand(python, script, "build");
        if (request.project.empty()) {
            arguments.emplace_back("--exe");
            arguments.emplace_back(request.executable.data(), request.executable.size());
        } else {
            arguments.emplace_back("--project");
            arguments.emplace_back(request.project.data(), request.project.size());
            // A project's web page and APK are no desktop app: the script makes each from the folder alone
            if (request.platform == ExportPlatform::Desktop) {
                arguments.emplace_back("--app");
                arguments.emplace_back("--play");
            }
        }
        arguments.emplace_back("--config");
        arguments.emplace_back(request.config == ExportConfig::Release ? "release" : "debug");
        if (request.platform != ExportPlatform::Desktop) {
            arguments.emplace_back("--platform");
            arguments.emplace_back(request.platform == ExportPlatform::Web ? "web" : "android");
        }
        // Joined: a folder as typed or a scene's name may start with a dash and would be read as an option of its own
        if (!request.outputDirectory.empty()) {
            arguments.emplace_back(Format("--out={}", request.outputDirectory));
        }
        for (const String& scene : request.excludedScenes) {
            arguments.emplace_back(Format("--exclude-scene={}", scene));
        }
        arguments.emplace_back("--cancel-on-stdin-close");
        return arguments;
    }

    Vector<String> BuildPackageRunLaunch(StringView python, StringView script, StringView packageDirectory) {
        Vector<String> arguments = ScriptCommand(python, script, "run");
        arguments.emplace_back("--dir");
        arguments.emplace_back(packageDirectory.data(), packageDirectory.size());
        return arguments;
    }

    Vector<String> BuildPackageServeLaunch(StringView python, StringView script, StringView packageDirectory) {
        Vector<String> arguments = ScriptCommand(python, script, "serve");
        arguments.emplace_back("--dir");
        arguments.emplace_back(packageDirectory.data(), packageDirectory.size());
        arguments.emplace_back("--open");
        arguments.emplace_back("--cancel-on-stdin-close");
        return arguments;
    }

    std::expected<String, String> ResolveExportExecutable(StringView programPath) {
        if (programPath.empty()) {
            return std::unexpected(String("The editor does not know which file it runs from"));
        }
        auto path = AbsolutePath(programPath);
        if (!path) {
            return std::unexpected(std::move(path.error()));
        }
#if defined(_WIN32)
        // A Windows shell starts a program by its name without the suffix and hands that name over
        if (!IsFile(*path)) {
            path->append(kExecutableSuffix.data(), kExecutableSuffix.size());
        }
#endif
        if (!IsFile(*path)) {
            return std::unexpected(Format("There is no file '{}' to export: start the editor by its path", *path));
        }
        return std::move(*path);
    }

    UniquePtr<IExportLauncher> MakeExportLauncher(uint64_t killGraceMs, ExportStoredRunner runTool) {
        return MakeUnique<SdlExportLauncher>(killGraceMs, std::move(runTool));
    }

}  // namespace BECore
