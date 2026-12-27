#pragma once

#include <BECore/File/File.h>
#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <Widgets/Export/ExportLaunch.h>
#include <Widgets/Export/ExportOutput.h>
#include <Widgets/Export/ExportProject.h>
#include <atomic>
#include <expected>

namespace BECore {

    // The export a downloaded macOS editor makes by itself: a project folder into an app of the package's own player, with no compiler and
    // no Python. `tools/export/data_project.py` with `package_app.py` makes the same app out of a build

    /// The processor this program is built for, as the zip of an exported app names it (`package_app.zip_name`): the app holds a copy of the
    /// package's programs, so it is built for this processor too
#if defined(__aarch64__) || defined(_M_ARM64)
    inline constexpr StringView kExportProcessor = "arm64";
#else
    inline constexpr StringView kExportProcessor = "x86_64";
#endif

    struct ExportAppRequest {
        /// The folder of the editor's package, `<bundle>.app/Contents/Resources`
        Path package;
        Path project;
        /// Empty: `<project>/dist/<Name>-app`, `<Name>-web-release` for the web, `<Name>-android-release` for Android. A relative one is below
        /// the working folder
        Path output;
        /// Which export it is: the app of `PlanExportApp`, the page of `PlanExportWeb` (`ExportWeb.h`) or the APK of `PlanExportAndroid`
        /// (`ExportAndroid.h`)
        ExportPlatform platform = ExportPlatform::Desktop;
        /// The folder of the person's signing key, which no export removes. Empty: `GetExportKeyFolder`
        Path keyFolder = {};
    };

    /// What an export was found to need before anything is written
    struct ExportAppPlan {
        ExportProject project;
        /// The package's `content/engine`, its cooked shaders among it
        Path engineContent;
        /// The package's `Contents/MacOS`
        Path binaries;
        /// The package's program in @ref binaries, renamed in the app
        String program;
        /// The other files of @ref binaries
        Vector<String> libraries;
        Path notices;
        Path icon;
        /// Canonical; the package replaces this folder as a whole
        Path output;
        String applicationConfig;
        String infoPlist;
    };

    /// The folder of the package around the program in @p executableDirectory when that package can export by itself: the resources of a macOS
    /// bundle of the editor whose program is the player, the one program that takes its name and start scene from a `project.xml`
    [[nodiscard]] Optional<Path> FindExportPackage(const Path& executableDirectory);

    /// `FindExportPackage` of the running program, asked once: the executable's folder does not move
    [[nodiscard]] const Optional<Path>& GetExportPackage();

    /// The arguments that start the app of the finished export in @p folder; an error when the folder's marker names none
    [[nodiscard]] std::expected<Vector<String>, String> BuildExportedAppRunLaunch(StringView folder);

    /// Everything that can be refused: the project, the package's files and the output folder. Writes nothing. Main thread: it reads XML
    [[nodiscard]] std::expected<ExportAppPlan, String> PlanExportApp(const ExportAppRequest& request);

    /**
     * @brief Makes the app and its zip into the plan's output folder, with the lines of the export script in @p log (`tools/export/CLAUDE.md`,
     * "Output")
     *
     * A failure or a cancel leaves the package that was there. Only copies files and runs tools, so any thread may call it; it blocks until it
     * ends. @p cancel is looked at between two files or tools, and a running tool gets it in its limits.
     *
     * @return the script's exit code: 0, 1 or `kExportExitCancelled`
     */
    [[nodiscard]] int RunExportApp(const ExportAppPlan& plan, File& log, ExportToolRunner runTool, const std::atomic<bool>& cancel);

}  // namespace BECore
