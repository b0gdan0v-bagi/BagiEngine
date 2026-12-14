#include "PackagedContent.h"

#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/Utils/EngineVersion.h>
#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_stdinc.h>

namespace BECore {

    namespace {

        constexpr StringView kBundleContentsFolder = "Contents";
        constexpr StringView kBundleResourcesFolder = "Resources";
        constexpr const char* kUserOrganization = "BagiEngine";
        constexpr const char* kUserApplication = "Player";
        constexpr StringView kNoProjectFolder = "no-project";

    }  // namespace

    Optional<PackagedContentRoots> FindPackagedContentRoots(const Path& folder) {
        // An empty folder would join into a relative path, and the working directory must not decide what the executable reads
        if (folder.Empty()) {
            return {};
        }
        const Optional<FileInfo> marker = GetFileInfo((folder / PackageLayout::kMarkerFile).View());
        if (!marker || marker->kind != FileKind::File) {
            return {};
        }
        const Path content = folder / PackageLayout::kContentFolder;
        PackagedContentRoots roots{content / PackageLayout::kEngineFolder, content / PackageLayout::kGameFolder, Path()};
        Path platform = content / PackageLayout::kPlatformFolder;
        if (const Optional<FileInfo> info = GetFileInfo(platform.View()); info && info->kind == FileKind::Directory) {
            roots.platform = std::move(platform);
        }
        return roots;
    }

    Path ExecutableDirectory() {
        const char* basePath = SDL_GetBasePath();  // owned by SDL
        return basePath != nullptr ? Path(basePath) : Path();
    }

    bool IsAppBundleFolder(const Path& folder) {
        StringView path = folder.View();
        // SDL_GetBasePath ends the folder with a separator, after which the last name is empty
        while (!path.empty() && PathIsSeparator(path.back())) {
            path.remove_suffix(1);
        }
        return PathFilename(path) == kBundleResourcesFolder && PathFilename(PathParent(path)) == kBundleContentsFolder;
    }

    Path BundleUserDirectory() {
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

    Path BundleNoProjectOverlay(const Path& userFolder) {
        return userFolder / kNoProjectFolder / kEngineVersion;
    }

}  // namespace BECore
