#include "AppRelease.h"

#include <BECore/File/File.h>
#include <BECore/Utils/AsciiText.h>
#include <BECore/Utils/VersionText.h>

namespace BECore {

    namespace {

        bool IsFile(const Path& path) {
            const Optional<FileInfo> info = GetFileInfo(path.View());
            return info && info->kind == FileKind::File;
        }

    }  // namespace

    Optional<AppRelease> FindAppRelease(const Vector<Path>& roots) {
        for (auto root = roots.rbegin(); root != roots.rend(); ++root) {
            const Path versionFile = *root / kAppVersionFile;
            if (!IsFile(versionFile)) {
                continue;
            }
            const auto text = ReadTextFile(versionFile.View());
            if (!text) {
                LOG_WARNING("The app has no version: {}", text.error());
                return {};
            }
            const StringView version = AsciiText::TrimWhitespace(*text);
            if (!ParseVersion(version)) {
                LOG_WARNING("The app has no version: '{}' is not MAJOR.MINOR.PATCH", versionFile.View());
                return {};
            }
            Path changelog = *root / kAppChangelogFile;
            if (!IsFile(changelog)) {
                changelog = Path();
            }
            return AppRelease{String(version), std::move(changelog)};
        }
        return {};
    }

}  // namespace BECore
