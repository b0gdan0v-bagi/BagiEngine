#pragma once

#include <BECore/File/File.h>
#include <BECore/Types/Types.h>
#include <Widgets/Export/Device/ExportAdb.h>
#include <Widgets/Export/ExportLaunch.h>
#include <atomic>
#include <cstdint>
#include <expected>

namespace BECore {

    /// The integer extra of `BagiActivity` that makes any APK log its frame report
    inline constexpr StringView kExportDeviceFramesExtra = "dev.bagi.frameReport";

    /// The frames a run measures, after the report's warm-up
    inline constexpr uint32_t kExportDeviceFrames = 180;
    inline constexpr uint32_t kExportDeviceTimeoutMs = 180'000;
    inline constexpr uint32_t kExportDevicePollMs = 1000;

    /// One APK to run on one device
    struct ExportDeviceRunRequest {
        String adb;
        /// Empty takes the only device that is ready
        String serial;
        String apk;
        /// The Android package of the APK
        String package;
        /// Where the picture of the screen is written, a file that is there being removed first; empty takes none
        String screenshot;
        uint32_t frames = kExportDeviceFrames;
        /// How long the app has, from its start, to log its report
        uint32_t timeoutMs = kExportDeviceTimeoutMs;
        /// Between two looks at the log
        uint32_t pollMs = kExportDevicePollMs;
    };

    /**
     * @brief Installs the APK, starts it, waits for its frame report and takes a picture of the screen; blocks, so a worker thread runs it
     *
     * The lines of the run go to @p log. @p report is one line of JSON, set however the run ends (`Device/CLAUDE.md`, "The result").
     * The exit codes are the export's: 0, 1 and `kExportExitCancelled`.
     */
    [[nodiscard]] int RunExportDevice(const ExportDeviceRunRequest& request, File& log, const ExportStoredRunner& runTool, const std::atomic<bool>& cancel, String& report);

    /// The same for the list of devices alone
    [[nodiscard]] int RunExportDeviceList(StringView adb, File& log, const ExportStoredRunner& runTool, const std::atomic<bool>& cancel, String& report);

    /// The devices of the report of a list; the error says why there is none
    [[nodiscard]] std::expected<Vector<ExportAdbDevice>, String> ParseExportDeviceList(StringView report);

}  // namespace BECore
