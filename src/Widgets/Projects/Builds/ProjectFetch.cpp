#include "ProjectFetch.h"

#include <BECore/Config/ContentVersion.h>
#include <BECore/File/File.h>
#include <BECore/FileSystem/ProjectFolder.h>
#include <Widgets/Projects/ProjectFolders.h>

namespace BECore {

    namespace {

        /// For a project whose name gives no folder name
        constexpr StringView kFallbackFolderName = "project";
        constexpr uint32_t kMaxSameNames = 1000;
        constexpr StringView kCancelled = "The download was cancelled";

    }  // namespace

    Vector<BagiCiBuild> LatestBuilds(const Vector<BagiCiBuild>& builds) {
        Vector<BagiCiBuild> latest;
        for (const BagiCiBuild& build : builds) {
            if (std::none_of(latest.begin(), latest.end(), [&build](const BagiCiBuild& kept) { return kept.project == build.project; })) {
                latest.push_back(build);
            }
        }
        return latest;
    }

    std::expected<Optional<Path>, String> ProjectFetch::Start(const Optional<String>& program, const BagiCiBuild& build) {
        if (_runner->IsRunning()) {
            return std::unexpected(String("Another project is downloading"));
        }
        if (Optional<Path> here = _library.FindBuild(build.id)) {
            return here;
        }
        if (build.contentVersion && *build.contentVersion > kContentVersion) {
            return std::unexpected(Format("'{}' was made by a newer editor: update the editor to open it", build.project));
        }
        if (!program) {
            return std::unexpected(Format("This computer has no {}", kBagiCiProgram));
        }
        auto folder = NewFolder(build.project);
        if (!folder) {
            return std::unexpected(std::move(folder.error()));
        }
        if (auto started = _runner->Start(BuildBagiCiGet(*program, folder->View(), build.id, build.project)); !started) {
            return std::unexpected(std::move(started.error()));
        }
        _build = build;
        _folder = std::move(*folder);
        _cancelled = false;
        return Optional<Path>();
    }

    Optional<std::expected<Path, String>> ProjectFetch::Poll() {
        const Optional<BagiCiAnswer> answer = _runner->Poll();
        if (!answer) {
            return std::nullopt;
        }
        std::expected<Path, String> result = _folder;
        const auto fetched = ReadBagiCiFetched(*answer);
        if (!fetched) {
            result = std::unexpected(fetched.error());
        } else if (!GetFileInfo((_folder / kProjectManifestFile).View())) {
            result = std::unexpected(Format("{} left no project in '{}'", kBagiCiProgram, _folder.View()));
        } else if (const auto recorded = _library.RecordFetched(_folder, {_build.project, _build.id, _build.sha256, _build.machine, _build.madeAt}); !recorded) {
            // The project is there all the same
            LOG_WARNING("Projects: where '{}' came from is not kept: {}", _folder.View(), recorded.error());
        }
        // Also over a success that came too late for the cancel: the person does not expect it to open
        if (_cancelled) {
            result = std::unexpected(String(kCancelled));
        }
        return result;
    }

    void ProjectFetch::Cancel() {
        if (_runner->IsRunning()) {
            _cancelled = true;
            _runner->Cancel();
        }
    }

    std::expected<Path, String> ProjectFetch::NewFolder(StringView project) const {
        const Path& base = _library.GetProjectsFolder();
        if (base.Empty()) {
            return std::unexpected(String("This computer has no documents folder"));
        }
        if (auto made = CreateDirectories(base.View()); !made) {
            return std::unexpected(std::move(made.error()));
        }
        String name = FolderNameOf(project);
        if (name.empty()) {
            name = String(kFallbackFolderName);
        }
        for (uint32_t number = 1; number <= kMaxSameNames; ++number) {
            const Path folder = base / (number == 1 ? name : Format("{} {}", name, number));
            // A link that leads nowhere has no info, and still takes the name
            if (!GetFileInfo(folder.View()) && !IsSymbolicLink(folder.View())) {
                return folder;
            }
        }
        return std::unexpected(Format("There are too many folders named '{}' in '{}'", name, base.View()));
    }

}  // namespace BECore
