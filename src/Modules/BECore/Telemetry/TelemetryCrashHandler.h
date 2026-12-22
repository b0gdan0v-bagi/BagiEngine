#pragma once

#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/PassKey.h>
#include <Events/SubscriptionHolder.h>
#include <cstddef>

namespace BECore {

    struct AssertEvent;
    struct LogEvent;

    /// The last log lines a crash report keeps, and how long each may be
    inline constexpr size_t kTelemetryCrashLogLines = 64;
    inline constexpr size_t kTelemetryCrashLogLineBytes = 256;

    /**
     * @brief The assert sites a run has reported, one report a site
     *
     * Kept by the channel, which outlives the handler that comes and goes with the consent.
     */
    struct TelemetryAssertSites {
        static constexpr size_t kMaxSites = 5;  ///< the reports of assertions of one run

        struct Site {
            const char* file = nullptr;  ///< a `__FILE__` literal
            int line = 0;
        };

        Array<Site, kMaxSites> sites;
        size_t count = 0;
    };

    /// The report files of one run: the crash, then one a site of TelemetryAssertSites
    inline constexpr size_t kTelemetryCrashReports = 1 + TelemetryAssertSites::kMaxSites;

    /**
     * @brief While it lives, a crash of the process and a failed ASSERT or FATALERROR write a report file (Telemetry/CLAUDE.md, "Crash reports")
     *
     * One per process: the hooks and the buffers the handler writes from are the process's. Made and destroyed on the main thread; an
     * assertion of any thread is reported.
     */
    class TelemetryCrashHandler final : public SubscriptionHolder {
    public:
        struct Setup {
            Array<Path, kTelemetryCrashReports> reports;  ///< the files of the run, in a folder that exists
            StringView app;
            StringView appVersion;
        };

        /// Null when one is already installed, a path is too long, or the system has no crashes to hook (the web). @p sites outlives it
        [[nodiscard]] static UniquePtr<TelemetryCrashHandler> Install(const Setup& setup, TelemetryAssertSites& sites);

        TelemetryCrashHandler(PassKey<TelemetryCrashHandler>, TelemetryAssertSites& sites);
        ~TelemetryCrashHandler() override;

    private:
        void OnLog(const LogEvent& event);
        /// Runs on the failing thread, under the lock of AssertEvent
        void OnAssert(const AssertEvent& event);

        TelemetryAssertSites& _sites;
    };

}  // namespace BECore
