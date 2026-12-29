#include "PackagedContent.h"

#include <BECore/File/File.h>
#include <BECore/File/TextReader.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/Utils/AsciiText.h>
#include <BECore/Utils/EngineVersion.h>
#include <BECore/Utils/Environment.h>
#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_stdinc.h>

namespace BECore {

    namespace {

        constexpr const char* kUserOrganization = "BagiEngine";
        constexpr StringView kNoProjectFolder = "no-project";

        /// The program, the kind of package and its switches that the marker names; a marker that cannot be read leaves @p roots as they are
        void ReadMarker(const Path& marker, PackagedContentRoots& roots) {
            const auto text = ReadTextFile(marker.View());
            if (!text) {
                return;
            }
            TextReader lines(*text);
            roots.program = String(lines.ReadLine().value_or(StringView()));
            const Optional<StringView> kind = lines.ReadLine();
            roots.editor = kind == PackageLayout::kEditorLine;
            roots.perAppWrites = kind == PackageLayout::kBundleLine;
            roots.noEditorSwitch = lines.ReadLine() == PackageLayout::kNoEditorSwitchLine;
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
        PackagedContentRoots roots{content / PackageLayout::kEngineFolder, content / PackageLayout::kAppFolder, Path()};
        Path platform = content / PackageLayout::kPlatformFolder;
        if (const Optional<FileInfo> info = GetFileInfo(platform.View()); info && info->kind == FileKind::Directory) {
            roots.platform = std::move(platform);
        }
        ReadMarker(markerFile, roots);
        return roots;
    }

    String PackageApplicationName(StringView program) {
        constexpr StringView kExecutableSuffix = ".exe";
        if (program.size() > kExecutableSuffix.size() && AsciiText::EqualsIgnoreCase(program.substr(program.size() - kExecutableSuffix.size()), kExecutableSuffix)) {
            program.remove_suffix(kExecutableSuffix.size());
        }
        return String(program);
    }

    String EditorApplicationName(StringView program) {
        const String name = PackageApplicationName(program);
        return StringView(name) == kPlainEditorProgram ? String(kEditorUserApplication) : Format("{} Editor", name);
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

    Path PackageUserDirectory(const char* application) {
        if (const Optional<String> configured = ReadEnvironmentVariable(kPackageUserDirectoryVariable)) {
            // Absolute now: the program may move its working folder afterwards
            return AbsoluteNormalPath(Path(*configured));
        }
        char* pref = SDL_GetPrefPath(kUserOrganization, application);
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
