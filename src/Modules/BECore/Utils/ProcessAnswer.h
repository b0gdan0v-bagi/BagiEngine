#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/ChildProcess.h>
#include <BECore/Utils/EnumUtils.h>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>

namespace BECore {

    /// Why a program gave no answer. One that did several of these is told by the first: past its time, then too long, then its code
    CORE_ENUM(ProcessAnswerFault, uint8_t, ExitCode, TooLong, TimedOut)

    struct ProcessAnswerError {
        ProcessAnswerFault fault = ProcessAnswerFault::ExitCode;
        int exitCode = 0;
        /// The end of standard error, as the program wrote it
        String errorTail;
    };

    /**
     * @brief The whole of standard output of a `ChildProcess`, taken without waiting; one program at a time, main thread only
     *
     * The lines are joined by line ends, with none after the last; empty lines before the first text are left out. A program that answers more
     * than the bound or runs past its time is terminated and gives no text. No sentence here: a caller words the fault.
     */
    class ProcessAnswer {
    public:
        /// Starts the program of @p options. One still read is dropped once the new one has started, and stays when it does not start
        [[nodiscard]] std::expected<void, String> Start(ChildProcessOptions options, size_t maxBytes, Optional<uint32_t> timeoutSeconds = {});

        /// Reads what arrived and gives the answer once, after the end of the program; nullopt while it runs or when none was started
        [[nodiscard]] Optional<std::expected<String, ProcessAnswerError>> Take();

        /// Ends a running program; no answer follows
        void Cancel();

        /// From `Start` until the answer is taken or cancelled
        [[nodiscard]] bool IsRunning() const {
            return _process != nullptr;
        }

    private:
        void Append(const String& line);
        void EndIfLate();

        UniquePtr<ChildProcess> _process;
        Vector<String> _lines;
        String _text;
        size_t _maxBytes = 0;
        Optional<uint32_t> _timeoutSeconds;
        std::chrono::steady_clock::time_point _startedAt;
        bool _tooLong = false;
        bool _timedOut = false;
    };

    /// @p errorTail as one line of a message: line ends as blanks, trimmed
    [[nodiscard]] String ErrorTailLine(StringView errorTail);

}  // namespace BECore
