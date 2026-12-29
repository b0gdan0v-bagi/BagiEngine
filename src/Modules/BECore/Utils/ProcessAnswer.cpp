#include "ProcessAnswer.h"

#include <BECore/Utils/AsciiText.h>

namespace BECore {

    std::expected<void, String> ProcessAnswer::Start(ChildProcessOptions options, size_t maxBytes, Optional<uint32_t> timeoutSeconds) {
        auto process = ChildProcess::Start(std::move(options));
        if (!process) {
            return std::unexpected(std::move(process.error()));
        }
        _process = std::move(*process);
        _text.clear();
        _maxBytes = maxBytes;
        _timeoutSeconds = timeoutSeconds;
        _startedAt = std::chrono::steady_clock::now();
        _tooLong = false;
        _timedOut = false;
        return {};
    }

    Optional<std::expected<String, ProcessAnswerError>> ProcessAnswer::Take() {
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
        std::expected<String, ProcessAnswerError> answer = std::move(_text);
        if (_timedOut || _tooLong || *exitCode != 0) {
            const ProcessAnswerFault fault = _timedOut ? ProcessAnswerFault::TimedOut : _tooLong ? ProcessAnswerFault::TooLong : ProcessAnswerFault::ExitCode;
            answer = std::unexpected(ProcessAnswerError{fault, *exitCode, _process->GetErrorTail()});
        }
        _process.reset();
        return answer;
    }

    void ProcessAnswer::Cancel() {
        if (_process) {
            _process->Terminate();
            _process.reset();
        }
    }

    void ProcessAnswer::Append(const String& line) {
        if (_tooLong) {
            return;
        }
        if (_text.size() + line.size() + 1 > _maxBytes) {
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

    void ProcessAnswer::EndIfLate() {
        if (_timeoutSeconds && !_timedOut && std::chrono::steady_clock::now() - _startedAt >= std::chrono::seconds(*_timeoutSeconds)) {
            _timedOut = true;
            _process->Terminate();
        }
    }

    String ErrorTailLine(StringView errorTail) {
        String line(errorTail.data(), errorTail.size());
        std::replace(line.begin(), line.end(), '\n', ' ');
        return String(AsciiText::TrimWhitespace(line));
    }

}  // namespace BECore
