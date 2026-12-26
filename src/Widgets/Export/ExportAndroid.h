#pragma once

#include <BECore/File/File.h>
#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <Widgets/Export/ExportAndroidProject.h>
#include <Widgets/Export/ExportApp.h>
#include <Widgets/Export/ExportOutput.h>
#include <Widgets/Export/ExportProject.h>
#include <atomic>
#include <expected>

namespace BECore {

    // The APK of a project folder as a downloaded macOS editor makes it, out of the ready Android player its package carries, with no SDK and
    // no JDK. `tools/export/android_project.py` (`package_from_player`) with `tools/mobile/android_apk.py` (`write_bundle`) makes the same APK
    // for the script, so the two change together

    /// The ready Android player of a package
    struct ExportAndroidPlayer {
        /// `android-player/`, as `export.py android-player` made it, unpacked
        Path folder;
        /// The program: its library in the APK, and what the content bundle is marked with
        String target;
        String abi;
    };

    /// The player the package's folder @p package carries; an error sentence when there is none, when it is of another engine version and
    /// when a part of it is missing
    [[nodiscard]] std::expected<ExportAndroidPlayer, String> FindExportAndroidPlayer(const Path& package);

    /// One file of the content an APK carries
    struct ExportBundleFile {
        /// Below the bundle's folder, `assets/bagi/`
        String name;
        Path source;
    };

    /// The content of the APK: the engine's of @p player with its cooked shaders and its phone settings, and the project at @p project.
    /// Sorted by name; `tools/export/tests/android_bundle_cases.json` holds this and the script to the same list and stamp
    [[nodiscard]] std::expected<Vector<ExportBundleFile>, String> ListExportAndroidBundle(const Path& player, const Path& project);

    /// What the app on the phone reads first: whether its unpacked content is this APK's, and which files that is
    struct ExportBundleIndex {
        /// A hash of every name and every file's bytes
        String stamp;
        /// The text of `bagi-files.txt`
        String text;
    };

    /// The index of @p files and of the marker that names @p target; @p checkpoint is asked between the pieces it reads
    [[nodiscard]] std::expected<ExportBundleIndex, String> MakeExportBundleIndex(StringView target, Span<const ExportBundleFile> files, FunctionRef<ExportOutcome()> checkpoint);

    /// What an APK was found to need before anything is written
    struct ExportAndroidPlan {
        ExportProject project;
        ExportAndroidSettings settings;
        ExportAndroidPlayer player;
        /// The player's manifest rewritten for the project
        Vector<uint8_t> manifest;
        /// The actions and axes of the project no finger can give
        Vector<String> withoutTouch;
        Path keyFolder;
        /// Canonical; the package replaces this folder as a whole
        Path output;
    };

    /**
     * @brief Everything that can be refused: the project, its Android settings, the package's player, the signing key's folder, the output
     * folder, by default `<project>/dist/<Name>-android-release`, and a system that cannot sign. Writes nothing. Main thread: it reads XML.
     */
    [[nodiscard]] std::expected<ExportAndroidPlan, String> PlanExportAndroid(const ExportAppRequest& request);

    /**
     * @brief Makes the signing key when there is none, then the APK into the plan's output folder, with the lines of the export script in @p log
     *
     * A failure or a cancel leaves the package that was there; the project is only read. Runs no tool, so any thread may call it; it blocks
     * until it ends. @p cancel is looked at between two pieces of a file.
     *
     * @return the script's exit code: 0, 1 or `kExportExitCancelled`
     */
    [[nodiscard]] int RunExportAndroid(const ExportAndroidPlan& plan, File& log, ExportToolRunner runTool, const std::atomic<bool>& cancel);

}  // namespace BECore
