#pragma once

#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>

namespace BECore {

    /// Below an app's content root: the version of an app that keeps a changelog, and the changelog. `tools/changelog/changelog.py` writes them
    /// and `tools/export/package_desktop.py` packages them under the same names
    inline constexpr StringView kAppVersionFile = "changelog/version.txt";
    inline constexpr StringView kAppChangelogFile = "CHANGELOG.md";

    struct AppRelease {
        String version;  ///< `MAJOR.MINOR.PATCH`
        Path changelog;  ///< empty when the root has no changelog
    };

    /// The release of the highest of @p roots (lowest first, as FileSystem::GetContentRoots) that has a version file. None when no root has one,
    /// and with a warning when that file cannot be read or holds no version
    [[nodiscard]] Optional<AppRelease> FindAppRelease(const Vector<Path>& roots);

}  // namespace BECore
