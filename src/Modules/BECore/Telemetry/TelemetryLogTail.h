#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <BECore/Utils/PassKey.h>
#include <Events/SubscriptionHolder.h>
#include <cstddef>

namespace BECore {

    struct LogEvent;

    /// The last log lines that are kept, and how long each may be
    inline constexpr size_t kTelemetryLogLines = 64;
    inline constexpr size_t kTelemetryLogLineBytes = 256;

    /**
     * @brief While it lives, the last lines the frame flush delivers are kept, for a crash report and a feedback
     *
     * One per process: the lines are the process's, since a signal handler gets no context of its own. Made and destroyed on the main
     * thread; its destructor forgets the lines.
     */
    class TelemetryLogTail final : public SubscriptionHolder {
    public:
        /// Null when one already lives
        [[nodiscard]] static UniquePtr<TelemetryLogTail> Start();

        explicit TelemetryLogTail(PassKey<TelemetryLogTail>);
        ~TelemetryLogTail() override;

        /**
         * @brief Calls @p visit with each kept line as `[Level] message`, the oldest first; with none while no tail lives.
         *
         * Async-signal-safe: no lock, no allocation. A call from another thread than the main one may see a line torn.
         */
        static void Visit(FunctionRef<void(StringView)> visit);

        /// A copy of the kept lines, the oldest first, for the main thread
        [[nodiscard]] static Vector<String> Copy();

    private:
        void OnLog(const LogEvent& event);
    };

}  // namespace BECore
