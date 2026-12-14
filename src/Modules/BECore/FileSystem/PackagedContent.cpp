#include "PackagedContent.h"

#include <BECore/File/File.h>
#include <BECore/File/TextReader.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/Utils/EngineVersion.h>
#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_stdinc.h>

namespace BECore {

    namespace {

        constexpr const char* kUserOrganization = "BagiEngine";
        constexpr const char* kUserApplication = "Player";
        constexpr StringView kNoProjectFolder = "no-project";

        /// Whether the second line of the marker says that the package is the editor's; false for a marker that cannot be read
        bool IsEditorMarker(const Path& marker) {
            const auto text = ReadTextFile(marker.View());
            if (!text) {
                return false;
            }
            TextReader lines(*text);
            static_cast<void>(lines.ReadLine());  // the executable
            return lines.ReadLine() == PackageLayout::kEditorLine;
        }

    }  // namespace

    Optional<PackagedContentRoots> FindPackagedContentRoots(const Path& folder) {
        // An empty folder would join into a relative path, and the working directory must not decide what the executable reads
        if (folder.Empty()) {
            return {};
        }
        const Path markerFile = folder / PackageLayout::kMarkerFile;
        const Optional<FileInfo> marker = GetFileInfo(markerFile.View());
        if (!marker || marker->kind != FileKind::File) {
            return {};
        }
        const Path content = folder / PackageLayout::kContentFolder;
        PackagedContentRoots roots{content / PackageLayout::kEngineFolder, content / PackageLayout::kGameFolder, Path()};
        Path platform = content / PackageLayout::kPlatformFolder;
        if (const Optional<FileInfo> info = GetFileInfo(platform.View()); info && info->kind == FileKind::Directory) {
            roots.platform = std::move(platform);
        }
        roots.editor = IsEditorMarker(markerFile);
        return roots;
    }

    Path ExecutableDirectory() {
        const char* basePath = SDL_GetBasePath();  // owned by SDL
        return basePath != nullptr ? Path(basePath) : Path();
    }

    bool MustLeaveWorkingFolder(const Path& workingFolder, const Path& packageFolder) {
        if (workingFolder.View() == "/") {
            return true;
        }
        for (StringView folder = workingFolder.View(); !folder.empty();) {
            if (IsSameFile(folder, packageFolder.View()).value_or(false)) {
                return true;
            }
            const StringView parent = PathParent(folder);
            if (parent.size() >= folder.size()) {
                break;  // a root is its own parent
            }
            folder = parent;
        }
        return false;
    }

    Path PackageUserDirectory() {
        if (const char* configured = SDL_getenv(kPackageUserDirectoryVariable); configured != nullptr && configured[0] != '\0') {
            // Absolute now: the program may move its working folder afterwards
            return AbsoluteNormalPath(Path(configured));
        }
        char* pref = SDL_GetPrefPath(kUserOrganization, kUserApplication);
        if (pref == nullptr) {
            return {};
        }
        Path folder(pref);
        SDL_free(pref);
        return folder;
    }

    Path PackageNoProjectOverlay(const Path& userFolder) {
        return userFolder / kNoProjectFolder / kEngineVersion;
    }

}  // namespace BECore
