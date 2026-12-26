#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <BECore/Utils/ToolProcess.h>
#include <cstdint>
#include <expected>

namespace BECore {

    struct ExportAppRequest;
    struct ExportDeviceRunRequest;

    /// The export script, relative to the engine checkout; its command line, output and exit codes: `tools/export/CLAUDE.md`
    inline constexpr StringView kExportScript = "tools/export/export.py";

    /// The script's exit code of an export that was cancelled
    inline constexpr int kExportExitCancelled = 3;

    /// How long a cancelled script has to end before it is killed. It has to be longer than the grace the script gives its own build
    /// (`KILL_GRACE_SECONDS`): killing the script first would leave the build running
    inline constexpr uint64_t kExportKillGraceMs = 15000;

    CORE_ENUM(ExportConfig, uint8_t, Debug, Release)

    CORE_ENUM(ExportPlatform, uint8_t, Desktop, Web, Android)

    /// What the script is asked to export
    struct ExportRequest {
        /// The running program, which names the game to export; not used with a @ref project
        StringView executable;
        /// A project folder of data to export instead: on the desktop as an app of its own, for the web as its page, for Android as its APK
        StringView project;
        ExportConfig config = ExportConfig::Debug;
        ExportPlatform platform = ExportPlatform::Desktop;
        /// Empty leaves the script's default
        StringView outputDirectory;
        /// The scenes the package goes without
        Span<const String> excludedScenes;
    };

    [[nodiscard]] Vector<String> BuildExportLaunch(StringView python, StringView script, const ExportRequest& request);

    /// The arguments that start the game of an exported desktop package
    [[nodiscard]] Vector<String> BuildPackageRunLaunch(StringView python, StringView script, StringView packageDirectory);

    /// The arguments that serve an exported web package and open its page in the browser. The process lives until it is cancelled
    [[nodiscard]] Vector<String> BuildPackageServeLaunch(StringView python, StringView script, StringView packageDirectory);

    /// @p programPath (`CommandLine::GetProgramPath`) made absolute, for the script's `--exe`. An error sentence when no file is there: a program
    /// started by a bare name from PATH cannot say where it is
    [[nodiscard]] std::expected<String, String> ResolveExportExecutable(StringView programPath);

    /// A started export, server or run on a device. Destroying a running one cancels it; only what runs on a thread of the editor (an export of the
    /// package, a run on a device and its list) and a send are waited for, their running tool being killed first
    class IExportProcess {
    public:
        virtual ~IExportProcess() = default;

        /// The exit code once the process has ended (negative: a signal ended it), nullopt while it runs. Never blocks. It is also what kills
        /// a cancelled process that outlives its grace, so a cancel that has to be sure is polled
        [[nodiscard]] virtual Optional<int> Poll() = 0;

        /// Asks the process to give up; `Poll` tells when it has
        virtual void Cancel() = 0;

        /// The line a send ends with (`Upload/ExportUpload.h`) or a run on a device or its list (`Device/ExportDeviceRun.h`), empty until it came
        /// and for every other process
        [[nodiscard]] virtual StringView GetReport() const {
            return {};
        }
    };

    /// Runs one tool for the export a package makes by itself; called on the export's thread
    using ExportStoredRunner = MoveOnlyFunction<std::expected<ToolResult, String>(Span<const StringView> argv, const ToolRunLimits& limits)>;

    /// Starts the processes of the Export panel (a test sets its own)
    class IExportLauncher {
    public:
        virtual ~IExportLauncher() = default;

        /// Starts @p arguments with the standard output and the standard error written to the file @p log, which is replaced
        [[nodiscard]] virtual std::expected<UniquePtr<IExportProcess>, String> Start(Span<const String> arguments, StringView log) = 0;

        /**
         * @brief Starts the export the editor's package makes by itself (`ExportApp.h`, `ExportWeb.h` for the web platform or
         * `ExportAndroid.h` for Android), with its lines written to the file @p log, which is replaced
         *
         * Main thread: everything that can be refused is found here, so a refusal is a failed start. The process must not outlive the launcher.
         */
        [[nodiscard]] virtual std::expected<UniquePtr<IExportProcess>, String> StartPackageExport(const ExportAppRequest& request, StringView log) = 0;

        /**
         * @brief Serves the web page in @p folder to this machine from within this program, for a package that has no script to serve it
         *
         * The file @p log is replaced with the script's line of the address, or of the reason when the server cannot listen; the process
         * then ends at once with exit code 1. Else it lives until it is cancelled.
         */
        [[nodiscard]] virtual std::expected<UniquePtr<IExportProcess>, String> StartPageServer(StringView folder, StringView log) = 0;

        /// Starts a send of packages (`StartExportUpload`), with its lines written to the file @p log, which is replaced
        [[nodiscard]] virtual std::expected<UniquePtr<IExportProcess>, String> StartUpload(Span<const String> arguments, StringView log) = 0;

        /// Starts a list of the devices of @p adb (`RunExportDeviceList`) on a thread of its own, with its lines written to the file @p log, which
        /// is replaced. The process must not outlive the launcher
        [[nodiscard]] virtual std::expected<UniquePtr<IExportProcess>, String> StartDeviceList(StringView adb, StringView log) = 0;

        /// The same for a run of an APK on a device (`RunExportDevice`)
        [[nodiscard]] virtual std::expected<UniquePtr<IExportProcess>, String> StartDeviceRun(const ExportDeviceRunRequest& request, StringView log) = 0;

        /// Starts @p arguments with no standard streams and forgets them: nothing tells how they ended
        [[nodiscard]] virtual std::expected<void, String> StartDetached(Span<const String> arguments) = 0;
    };

    /// The launcher over SDL processes; @p killGraceMs is `kExportKillGraceMs` outside a test, and an empty @p runTool runs the system's tools
    [[nodiscard]] UniquePtr<IExportLauncher> MakeExportLauncher(uint64_t killGraceMs = kExportKillGraceMs, ExportStoredRunner runTool = {});

}  // namespace BECore
