#pragma once

#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>

namespace BECore {

    /// The names of an exported desktop package that the executable reads. `tools/export/package_desktop.py` writes the same ones
    struct PackageLayout {
        static constexpr StringView kMarkerFile = "bagi-package.txt";  // beside the executable
        static constexpr StringView kContentFolder = "content";
        static constexpr StringView kEngineFolder = "engine";  // below the content folder, as is the game's
        static constexpr StringView kGameFolder = "game";
        static constexpr StringView kPlatformFolder = "platform";  // optional: the overlay of a platform (a phone's mobile/config, an app bundle's), on top of the game
    };

    /// The content roots of a package, the engine's below the game's, and the platform's overlay on top when the package has one
    struct PackagedContentRoots {
        Path engine;
        Path game;
        Path platform;  // empty when the package has no platform folder (a desktop export of a game)
    };

    /// The content roots of the package in @p folder; none when the folder has no marker file, and for an empty @p folder
    [[nodiscard]] Optional<PackagedContentRoots> FindPackagedContentRoots(const Path& folder);

    /// The folder of the running executable as `SDL_GetBasePath` says it; empty when the system cannot say
    [[nodiscard]] Path ExecutableDirectory();

    /// The variable that names a bundle's per-user folder instead of the system's, so a test run leaves the person's folder alone
    inline constexpr const char* kPackageUserDirectoryVariable = "BAGI_PACKAGE_USER_DIR";

    /// Whether @p folder is the resource folder of a macOS app bundle, `.../Contents/Resources`, which SDL gives as the folder of the bundle's executable
    [[nodiscard]] bool IsAppBundleFolder(const Path& folder);

    /**
     * @brief Where an app bundle writes, since its own files are sealed by the signature
     *
     * The folder of kPackageUserDirectoryVariable when set, made absolute but not made; else SDL's per-user folder, which SDL makes.
     * Empty when the system gives none.
     */
    [[nodiscard]] Path BundleUserDirectory();

    /// The content overlay of a bundle run without a project, below @p userFolder. One per engine version: an update must not be shadowed by older edits
    [[nodiscard]] Path BundleNoProjectOverlay(const Path& userFolder);

}  // namespace BECore
