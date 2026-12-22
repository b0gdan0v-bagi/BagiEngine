#pragma once

#include <BECore/Telemetry/TelemetryEvents.h>
#include <BECore/Types/Types.h>
#include <cstddef>

namespace BECore {

    /**
     * @brief The text of a crash report: `key: value` lines, the kind first, then kStack with its lines, then kLog with its lines
     *
     * The crash handler writes it, in a page the script "bagi-web-crash" of web/shell.html; ParseTelemetryCrashReport reads it in a later run.
     */
    struct TelemetryCrashFormat {
        static constexpr StringView kSeparator = ": ";
        static constexpr StringView kKind = "kind";
        static constexpr StringView kReason = "reason";
        static constexpr StringView kEngine = "engine";
        static constexpr StringView kApp = "app";
        static constexpr StringView kAppVersion = "appVersion";
        static constexpr StringView kContentVersion = "contentVersion";
        static constexpr StringView kPlatform = "platform";
        static constexpr StringView kImage = "image";
        static constexpr StringView kStream = "stream";    // of the run, in a page's report: it has no file name to hold it
        static constexpr StringView kStarted = "started";  // as kStream
        static constexpr StringView kStack = "stack:";
        static constexpr StringView kLog = "log:";
    };

    /// The largest report read
    inline constexpr size_t kMaxTelemetryCrashReportBytes = 256 * 1024;

    /**
     * @brief The record of a report; `stream` and `started` only where the text names them: a report file's name holds them
     *
     * A report the crash cut short gives what it has. @p homeFolder and the value of a `token=` are replaced in every text: a record
     * leaves the device.
     *
     * @return nullopt for a text without a kind
     */
    [[nodiscard]] Optional<TelemetryCrash> ParseTelemetryCrashReport(StringView text, StringView homeFolder);

}  // namespace BECore
