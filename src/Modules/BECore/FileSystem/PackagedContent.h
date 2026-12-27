#pragma once

#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>

namespace BECore {

    /// The names of an exported desktop package that the executable reads. `tools/export/package_desktop.py` and `package_app.py` write the same ones
    struct PackageLayout {
        static constexpr StringView kMarkerFile = "bagi-package.txt";  // beside the executable
        static constexpr StringView kEditorLine = "editor";            // the marker's second line in a package of the editor
        static constexpr StringView kBundleLine = "app";               // the marker's second line in a package whose program has a per-user folder of its own
        // The marker's third line, written by the editor's export alone: its app runs the editor's program, whose developer chords a player must not reach
        static constexpr StringView kNoEditorSwitchLine = "no-editor-switch";
        static constexpr StringView kContentFolder = "content";
        static constexpr StringView kEngineFolder = "engine";  // below the content folder, as is the app's
        static constexpr StringView kAppFolder = "app";
        static constexpr StringView kPlatformFolder = "platform";  // optional: the overlay of a platform (a phone's mobile/config, an app bundle's), on top of the app
    };

    /// The content roots of a package, the engine's below the app's, and the platform's overlay on top when the package has one
    struct PackagedContentRoots {
        Path engine;
        Path app;
        Path platform;                // empty when the package has no platform folder (a desktop export of a product)
        String program;               // the executable's name, the marker's first line
        bool editor = false;          // a package of the editor: the program keeps its writes out of it (main.cpp)
        bool perAppWrites = false;    // a release package of an app: the writes go to the user folder named after the program
        bool noEditorSwitch = false;  // Ctrl+Shift+E opens no editor over the package and Ctrl+Shift+P no profiler (main.cpp)
    };

    /// The content roots of the package in @p folder; none when the folder has no marker file, and for an empty @p folder
    [[nodiscard]] Optional<PackagedContentRoots> FindPackagedContentRoots(const Path& folder);

    /// The folder of the running executable as `SDL_GetBasePath` says it; empty when the system cannot say
    [[nodiscard]] Path ExecutableDirectory();

    /// The name a package's program has its per-user folder under: @p program, the marker's first line, without a trailing `.exe` of any letter
    /// case, so a Windows package and a macOS app of the same app share the name. A name that is only `.exe` stays as it is
    [[nodiscard]] String PackageApplicationName(StringView program);

    /// The variable that names a package's per-user folder instead of the system's, so a test run leaves the person's folder alone
    inline constexpr const char* kPackageUserDirectoryVariable = "BAGI_PACKAGE_USER_DIR";

    /// The per-user folder of the player and of the plain editor, and the one that keeps the values of a project's scripts for either
    inline constexpr const char* kEditorUserApplication = "Player";

    /// The program of the plain editor's package, the player
    inline constexpr StringView kPlainEditorProgram = "BagiPlayer";

    /// The name a package of the editor has its per-user folder under, from @p program, the marker's first line: kEditorUserApplication for the
    /// plain editor, else `<program> Editor`, apart from the editor of another app and from that app's own game package
    [[nodiscard]] String EditorApplicationName(StringView program);

    /**
     * @brief Whether the program of a package that takes no writes must not keep @p workingFolder as its working folder
     *
     * True for the root `/` (Finder and `open` start an app there, where no relative write succeeds) and for @p packageFolder or a folder
     * below it (a double click on Windows starts there). The folders are compared as files, not as text, so another letter case or a link
     * is the same folder. An empty or missing @p packageFolder holds nothing.
     */
    [[nodiscard]] bool MustLeaveWorkingFolder(const Path& workingFolder, const Path& packageFolder);

    /**
     * @brief Where a package that takes no writes puts them instead
     *
     * The folder of kPackageUserDirectoryVariable when set, made absolute but not made; else SDL's per-user folder of @p application,
     * which SDL makes. Empty when the system gives none.
     */
    [[nodiscard]] Path PackageUserDirectory(const char* application = kEditorUserApplication);

    /// The content overlay of such a package run without a project, below @p userFolder. One per engine version: an update must not be shadowed by older edits
    [[nodiscard]] Path PackageNoProjectOverlay(const Path& userFolder);

}  // namespace BECore
