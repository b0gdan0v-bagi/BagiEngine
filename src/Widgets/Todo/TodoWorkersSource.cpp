#include "TodoWorkersSource.h"

#include <BECore/File/File.h>
#include <BECore/Time/FrameWake.h>
#include <BECore/Utils/EngineTools.h>
#include <BECore/Utils/ProcessAnswer.h>
#include <SDL3/SDL_platform_defines.h>
#include <SDL3/SDL_stdinc.h>
#include <Widgets/Todo/TodoText.h>

namespace BECore {

    namespace {

        constexpr StringView kEngineFolderName = "engine";
        constexpr StringView kGitEntry = ".git";

        /// The last non-empty line of @p errors with its control characters as blanks, cut: one line for the tab, never the whole output
        String LastErrorLine(StringView errors) {
            const StringView trimmed = TrimTodoText(errors);
            const size_t lineStart = trimmed.rfind('\n');
            String line(CutTodoText(TrimTodoText(lineStart == StringView::npos ? trimmed : trimmed.substr(lineStart + 1)), kMaxTodoWorkersErrorBytes));
            for (char& symbol : line) {
                if (static_cast<unsigned char>(symbol) < ' ' || symbol == '\x7F') {
                    symbol = ' ';
                }
            }
            return line;
        }

        class ProcessSource final : public ITodoWorkersSource {
        public:
            ProcessSource(TodoWorkersLaunch launch, bool available) : _launch(std::move(launch)), _available(available) {}

            [[nodiscard]] bool IsAvailable() const override {
                return _available;
            }

            std::expected<void, String> Start() override {
                if (!_available) {
                    return std::unexpected(String("there is no worker.py beside this engine"));
                }
                if (_answer.IsRunning()) {
                    return std::unexpected(String("the workers are being read already"));
                }
                ChildProcessOptions options;
                options.arguments = _launch.arguments;
                options.workingDirectory = _launch.workingDirectory;
                options.killGraceMs = kTodoWorkersKillGraceMs;
                options.onActivity = [] { WakeMainLoop(); };
                return _answer.Start(std::move(options), _launch.maxAnswerBytes, _launch.timeoutSeconds);
            }

            Optional<std::expected<String, String>> TakeAnswer() override {
                Optional<std::expected<String, ProcessAnswerError>> answer = _answer.Take();
                if (!answer) {
                    return std::nullopt;
                }
                if (answer->has_value()) {
                    return std::expected<String, String>(std::move(**answer));
                }
                return std::expected<String, String>(std::unexpected(Sentence(answer->error())));
            }

            void Cancel() override {
                _answer.Cancel();
            }

            [[nodiscard]] bool IsRunning() const override {
                return _answer.IsRunning();
            }

        private:
            [[nodiscard]] String Sentence(const ProcessAnswerError& error) const {
                switch (error.fault) {
                    case ProcessAnswerFault::TimedOut:
                        return Format("the command did not end in {} seconds", _launch.timeoutSeconds);
                    case ProcessAnswerFault::TooLong:
                        return Format("the answer is over {} bytes", _launch.maxAnswerBytes);
                    case ProcessAnswerFault::ExitCode:
                        break;
                }
                return Format("the command ended with {}: {}", error.exitCode, LastErrorLine(error.errorTail));
            }

            TodoWorkersLaunch _launch;
            bool _available = false;
            ProcessAnswer _answer;
        };

        bool HasGit(StringView folder) {
            return GetFileInfo(String((Path(folder) / kGitEntry).View())).has_value();
        }

    }  // namespace

    TodoWorkersLaunch BuildTodoWorkersLaunch(StringView python, StringView script, StringView root) {
        TodoWorkersLaunch launch;
        launch.arguments = {String(python), String(script), "list", "--json", "--store", "--usage"};
        launch.workingDirectory = String(root);
        return launch;
    }

    String ResolveTodoWorkersRoot(StringView script, FunctionRef<bool(StringView)> hasGit) {
        // `<root>/tools/todo/worker.py`: three levels up
        const Path root = Path(script).Parent().Parent().Parent();
        const Path parent = root.Parent();
        if (root.Filename().View() == kEngineFolderName && !parent.Empty() && hasGit(parent.View())) {
            return String(parent.View());
        }
        return String(root.View());
    }

    String TodoWorkersPython(StringView configured, bool windows) {
        if (!configured.empty()) {
            return String(configured);
        }
        return String(windows ? "python" : "python3");
    }

    UniquePtr<ITodoWorkersSource> MakeTodoWorkersSource(TodoWorkersLaunch launch) {
        return MakeUnique<ProcessSource>(std::move(launch), true);
    }

    UniquePtr<ITodoWorkersSource> MakeDesktopTodoWorkersSource(const FileSystem& files) {
        WarnOfProjectTool(files, kTodoWorkersScript);
        const Optional<Path> script = FindProgramScript(files, kTodoWorkersScript);
        if (!script) {
            return MakeUnique<ProcessSource>(TodoWorkersLaunch{}, false);
        }
#if defined(SDL_PLATFORM_WINDOWS)
        constexpr bool kWindows = true;
#else
        constexpr bool kWindows = false;
#endif
        const char* configured = SDL_getenv("BAGI_PYTHON");
        const String python = TodoWorkersPython(configured != nullptr ? StringView(configured) : StringView(), kWindows);
        const String root = ResolveTodoWorkersRoot(script->View(), [](StringView folder) { return HasGit(folder); });
        return MakeUnique<ProcessSource>(BuildTodoWorkersLaunch(python, script->View(), root), true);
    }

}  // namespace BECore
