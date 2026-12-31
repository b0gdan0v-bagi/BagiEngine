#include "BagiCiRunner.h"

#include <BECore/Time/FrameWake.h>
#include <BECore/Utils/ChildProcess.h>
#include <SDL3/SDL_timer.h>

namespace BECore {

    namespace {

        /// A report is one line, and a longer one is dropped whole, as if the program had said nothing. A list has no bound of its own, since
        /// the server keeps some kinds until the owner deletes them: this bounds the memory of one command, far above the lists seen
        constexpr size_t kMaxReportBytes = 4 * 1024 * 1024;
        /// Reading the error tail copies it, so not every frame
        constexpr uint64_t kProgressPeriodMs = 200;
        constexpr char kReportStart = '{';

        class ProcessRunner final : public IBagiCiRunner {
        public:
            std::expected<void, String> Start(Vector<String> arguments) override {
                if (_child) {
                    return std::unexpected(String("bagi-ci is running already"));
                }
                ChildProcessOptions options;
                options.arguments = std::move(arguments);
                options.maxLineBytes = kMaxReportBytes;
                options.onActivity = [] { WakeMainLoop(); };
                auto child = ChildProcess::Start(std::move(options));
                if (!child) {
                    return std::unexpected(std::move(child.error()));
                }
                _child = std::move(*child);
                _report.clear();
                _progress = {};
                _readProgressAt = 0;
                return {};
            }

            Optional<BagiCiAnswer> Poll() override {
                if (!_child) {
                    return std::nullopt;
                }
                const Optional<int> exitCode = _child->Poll(_lines);
                for (String& line : _lines) {
                    if (!line.empty() && line.front() == kReportStart) {
                        _report = std::move(line);
                    }
                }
                if (!exitCode) {
                    ReadProgress();
                    return std::nullopt;
                }
                BagiCiAnswer answer{*exitCode, std::move(_report), _child->GetErrorTail()};
                _report.clear();
                _child.reset();
                return answer;
            }

            BagiCiProgress GetProgress() const override {
                return _progress;
            }

            void Cancel() override {
                if (_child) {
                    _child->Terminate();
                }
            }

            bool IsRunning() const override {
                return _child != nullptr;
            }

        private:
            void ReadProgress() {
                const uint64_t now = SDL_GetTicks();
                if (now < _readProgressAt) {
                    return;
                }
                _readProgressAt = now + kProgressPeriodMs;
                if (const Optional<BagiCiProgress> progress = ParseBagiCiProgress(_child->GetErrorTail())) {
                    _progress = *progress;
                }
            }

            UniquePtr<ChildProcess> _child;
            Vector<String> _lines;
            String _report;
            BagiCiProgress _progress;
            uint64_t _readProgressAt = 0;
        };

    }  // namespace

    UniquePtr<IBagiCiRunner> MakeBagiCiRunner() {
        return MakeUnique<ProcessRunner>();
    }

}  // namespace BECore
