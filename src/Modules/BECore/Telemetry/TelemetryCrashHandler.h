#pragma once

#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/PassKey.h>
#include <Events/SubscriptionHolder.h>
#include <cstddef>

namespace BECore {

    struct LogEvent;

    /// The last log lines a crash report keeps, and how long each may be
    inline constexpr size_t kTelemetryCrashLogLines = 64;
    inline constexpr size_t kTelemetryCrashLogLineBytes = 256;

    /**
     * @brief While it lives, a crash of the process writes a report file (Telemetry/CLAUDE.md, "Crash reports")
     *
     * One per process: the hooks and the buffers the handler writes from are the process's. Main thread only.
     */
    class TelemetryCrashHandler final : public SubscriptionHolder {
    public:
        struct Setup {
            Path crashReport;  ///< the file a crash writes, in a folder that exists
            StringView app;
            StringView appVersion;
        };

        /// Null when one is already installed, the path is too long, or the system has no crashes to hook (the web)
        [[nodiscard]] static UniquePtr<TelemetryCrashHandler> Install(const Setup& setup);

        explicit TelemetryCrashHandler(PassKey<TelemetryCrashHandler>);
        ~TelemetryCrashHandler() override;

    private:
        void OnLog(const LogEvent& event);
    };

}  // namespace BECore
