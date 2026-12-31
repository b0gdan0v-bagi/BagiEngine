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
        if (IsRunning()) {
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
        if (auto started = _runner->Start(BuildBagiCiGet(*program, BagiCiKinds::project, folder->View(), build.id, build.project)); !started) {
            return std::unexpected(std::move(started.error()));
        }
        _build = build;
        _folder = std::move(*folder);
        _cancelled = false;
        return Optional<Path>();
    }

    Optional<std::expected<Path, String>> ProjectFetch::Poll() {
        if (_reading.IsRunning()) {
            return PollReading();
        }
        const Optional<BagiCiAnswer> answer = _runner->Poll();
        if (!answer) {
            return std::nullopt;
        }
        const auto fetched = ReadBagiCiFetched(*answer);
        if (!fetched) {
            return Answered(std::unexpected(fetched.error()));
        }
        if (!GetFileInfo((_folder / kProjectManifestFile).View())) {
            return Answered(std::unexpected(Format("{} left no project in '{}'", kBagiCiProgram, _folder.View())));
        }
        Vector<FingerprintTarget> targets;
        targets.push_back({_folder, {}});
        _reading.Start(std::move(targets));
        return PollReading();
    }

    Optional<std::expected<Path, String>> ProjectFetch::PollReading() {
        Optional<Vector<ProjectFingerprint>> read = _reading.Poll();
        if (!read) {
            return std::nullopt;
        }
        ProjectFingerprint& files = read->front();
        if (!files.error.empty()) {
            LOG_WARNING("Projects: what '{}' holds cannot be told: {}", _folder.View(), files.error);
        }
        const ProjectBuildRecord record{_build.project, _build.id, _build.sha256, _build.machine, _build.madeAt, std::move(files.files.fingerprint), std::move(files.files.stamp)};
        if (const auto recorded = _library.RecordBuild(_folder, record); !recorded) {
            // The project is there all the same
            LOG_WARNING("Projects: where '{}' came from is not kept: {}", _folder.View(), recorded.error());
        }
        return Answered(_folder);
    }

    std::expected<Path, String> ProjectFetch::Answered(std::expected<Path, String> result) const {
        // Also over a success that came too late for the cancel: the person does not expect it to open
        if (_cancelled) {
            return std::unexpected(String(kCancelled));
        }
        return result;
    }

    void ProjectFetch::Cancel() {
        if (IsRunning()) {
            _cancelled = true;
        }
        // The reading goes on: a downloaded folder gets its record
        if (_runner->IsRunning()) {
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
