#include "TodoWorkersSource.h"

#include <BECore/File/File.h>
#include <BECore/Time/FrameWake.h>
#include <BECore/Utils/ChildProcess.h>
#include <BECore/Utils/EngineTools.h>
#include <SDL3/SDL_platform_defines.h>
#include <SDL3/SDL_stdinc.h>
#include <Widgets/Todo/TodoText.h>
#include <chrono>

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
                if (_process) {
                    return std::unexpected(String("the workers are being read already"));
                }
                ChildProcessOptions options;
                options.arguments = _launch.arguments;
                options.workingDirectory = _launch.workingDirectory;
                options.killGraceMs = kTodoWorkersKillGraceMs;
                options.onActivity = [] { WakeMainLoop(); };
                auto process = ChildProcess::Start(std::move(options));
                if (!process) {
                    return std::unexpected(std::move(process.error()));
                }
                _process = std::move(*process);
                _text.clear();
                _tooLong = false;
                _timedOut = false;
                _startedAt = std::chrono::steady_clock::now();
                return {};
            }

            Optional<std::expected<String, String>> TakeAnswer() override {
                if (!_process) {
                    return std::nullopt;
                }
                const Optional<int> exitCode = _process->Poll(_lines);
                for (const String& line : _lines) {
                    Append(line);
                }
                if (!exitCode) {
                    EndIfLate();
                    return std::nullopt;
                }
                std::expected<String, String> answer = std::move(_text);
                if (_timedOut) {
                    answer = std::unexpected(Format("the command did not end in {} seconds", _launch.timeoutSeconds));
                } else if (_tooLong) {
                    answer = std::unexpected(Format("the answer is over {} bytes", _launch.maxAnswerBytes));
                } else if (*exitCode != 0) {
                    answer = std::unexpected(Format("the command ended with {}: {}", *exitCode, LastErrorLine(_process->GetErrorTail())));
                }
                _process.reset();
                return answer;
            }

            void Cancel() override {
                if (_process) {
                    _process->Terminate();
                    _process.reset();
                }
            }

            [[nodiscard]] bool IsRunning() const override {
                return _process != nullptr;
            }

        private:
            /// The lines are joined by a line end, with none after the last
            void Append(const String& line) {
                if (_tooLong) {
                    return;
                }
                if (_text.size() + line.size() + 1 > _launch.maxAnswerBytes) {
                    _tooLong = true;
                    _text.clear();
                    _process->Terminate();
                    return;
                }
                if (!_text.empty()) {
                    _text.push_back('\n');
                }
                _text.append(line);
            }

            void EndIfLate() {
                const auto limit = std::chrono::seconds(_launch.timeoutSeconds);
                if (!_timedOut && std::chrono::steady_clock::now() - _startedAt >= limit) {
                    _timedOut = true;
                    _process->Terminate();
                }
            }

            TodoWorkersLaunch _launch;
            bool _available = false;
            UniquePtr<ChildProcess> _process;
            Vector<String> _lines;
            String _text;
            bool _tooLong = false;
            bool _timedOut = false;
            std::chrono::steady_clock::time_point _startedAt;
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
