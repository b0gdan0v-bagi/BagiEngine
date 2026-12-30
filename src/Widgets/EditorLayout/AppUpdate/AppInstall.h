#pragma once

#include <BECore/File/File.h>
#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <cstdint>
#include <expected>

namespace BECore {

    /// Whether a name inside an archive stays below the folder it is unpacked into: relative, with no `..` segment
    [[nodiscard]] bool IsSafeArchiveName(StringView name);

    /// Makes an empty folder `.<name of app>.update-<random>` beside @p app, on its volume, so that the swap is two renames
    [[nodiscard]] std::expected<Path, String> MakeStagingFolder(const Path& app);

    /// Removes a staging folder and all in it; a failure is a log line
    void RemoveStagingFolder(const Path& staging);

    /**
     * Removes every folder beside @p app that is named as MakeStagingFolder(app) names one: what a run that crashed or was killed left.
     * A link of that name and a file stay. The caller knows that nobody uses those folders: no other process runs the program.
     */
    void RemoveLeftoverStagingFolders(const Path& app);

    /// A downloaded build and the installed app it is to replace
    struct AppUpdatePackage {
        Path app;            ///< the installed bundle
        Path archive;        ///< the downloaded zip
        Path staging;        ///< of MakeStagingFolder(app)
        uint64_t build = 0;  ///< the build the site offered
        String requirement;  ///< ReadUpdateRequirement(app)
    };

    /**
     * Unpacks the archive into the staging folder and checks what came out: one app at its top that is the same program, the offered build,
     * above the installed one, and signed as @p package.requirement says. Gives the checked app; a refusal removes the staging folder.
     * It blocks for as long as the system's tools take, on any thread.
     */
    [[nodiscard]] std::expected<Path, String> StageAppUpdate(const AppUpdatePackage& package);

    /// Why SwapApp did not finish
    struct AppSwapFailure {
        String message;
        /// The old app could not be put back: its only copy is in the staging folder, which must stay
        bool oldAppStaged = false;
    };

    /// Where SwapApp moves the installed app, inside @p staging
    [[nodiscard]] Path MakeRetiredAppPath(const Path& staging);

    /// How SwapApp moves a folder: RenameFile, or in a test one that fails where a file system cannot be made to
    using AppRename = FunctionRef<std::expected<void, String>(StringView from, StringView to)>;

    /**
     * Puts @p candidate where @p app is and moves @p app to `<staging>/old.app`, by two renames; when the second fails the old app goes back.
     * The running program loads files of its bundle as it goes, so call it only when nothing reads the bundle any more.
     */
    [[nodiscard]] std::expected<void, AppSwapFailure> SwapApp(const Path& app, const Path& candidate, const Path& staging, AppRename rename = &RenameFile);

}  // namespace BECore
