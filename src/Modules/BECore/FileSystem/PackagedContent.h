#pragma once

#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>

namespace BECore {

    /// The names of an exported desktop package that the executable reads. `tools/export/package_desktop.py` and `package_app.py` write the same ones
    struct PackageLayout {
        static constexpr StringView kMarkerFile = "bagi-package.txt";  // beside the executable
        static constexpr StringView kEditorLine = "editor";            // the marker's second line in a package of the editor
        static constexpr StringView kContentFolder = "content";
        static constexpr StringView kEngineFolder = "engine";  // below the content folder, as is the game's
        static constexpr StringView kGameFolder = "game";
        static constexpr StringView kPlatformFolder = "platform";  // optional: the overlay of a platform (a phone's mobile/config, an app bundle's), on top of the game
    };

    /// The content roots of a package, the engine's below the game's, and the platform's overlay on top when the package has one
    struct PackagedContentRoots {
        Path engine;
        Path game;
        Path platform;        // empty when the package has no platform folder (a desktop export of a game)
        bool editor = false;  // a package of the editor: the program keeps its writes out of it (main.cpp)
    };

    /// The content roots of the package in @p folder; none when the folder has no marker file, and for an empty @p folder
    [[nodiscard]] Optional<PackagedContentRoots> FindPackagedContentRoots(const Path& folder);

    /// The folder of the running executable as `SDL_GetBasePath` says it; empty when the system cannot say
    [[nodiscard]] Path ExecutableDirectory();

    /// The variable that names an editor package's per-user folder instead of the system's, so a test run leaves the person's folder alone
    inline constexpr const char* kPackageUserDirectoryVariable = "BAGI_PACKAGE_USER_DIR";

    /**
     * @brief Whether an editor package's program must not keep @p workingFolder as its working folder
     *
     * True for the root `/` (Finder and `open` start an app there, where no relative write succeeds) and for @p packageFolder or a folder
     * below it (a double click on Windows starts there). The folders are compared as files, not as text, so another letter case or a link
     * is the same folder. An empty or missing @p packageFolder holds nothing.
     */
    [[nodiscard]] bool MustLeaveWorkingFolder(const Path& workingFolder, const Path& packageFolder);

    /**
     * @brief Where an editor package writes, since nothing is written into the package itself
     *
     * The folder of kPackageUserDirectoryVariable when set, made absolute but not made; else SDL's per-user folder, which SDL makes.
     * Empty when the system gives none.
     */
    [[nodiscard]] Path PackageUserDirectory();

    /// The content overlay of an editor package run without a project, below @p userFolder. One per engine version: an update must not be shadowed by older edits
    [[nodiscard]] Path PackageNoProjectOverlay(const Path& userFolder);

}  // namespace BECore
