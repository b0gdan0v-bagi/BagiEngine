#include "ProjectSend.h"

#include <BECore/File/File.h>
#include <BECore/FileSystem/ProjectFolder.h>

namespace BECore {

    namespace {

        constexpr StringView kCancelled = "The send was cancelled";

    }  // namespace

    std::expected<void, String> ProjectSend::Start(const Optional<String>& program, const Path& folder, StringView note) {
        if (_running) {
            return std::unexpected(String("Another project is being sent"));
        }
        if (!program) {
            return std::unexpected(Format("This computer has no {}", kBagiCiProgram));
        }
        if (!GetFileInfo((folder / kProjectManifestFile).View())) {
            return std::unexpected(Format("There is no project in '{}'", folder.View()));
        }
        const Optional<ProjectBuildRecord> from = ReadProjectBuildRecord(folder);
        _program = *program;
        _note = BuildBagiCiNote(note, from ? Optional<int64_t>(from->build) : std::nullopt);
        _folder = folder;
        _running = true;
        _cancelled = false;
        Vector<FingerprintTarget> targets;
        targets.push_back({folder, {}});
        _reading.Start(std::move(targets));
        return {};
    }

    Optional<std::expected<BagiCiSent, String>> ProjectSend::Poll() {
        if (!_running) {
            return std::nullopt;
        }
        if (!_runner->IsRunning()) {
            return PollReading();
        }
        const Optional<BagiCiAnswer> answer = _runner->Poll();
        if (!answer) {
            return std::nullopt;
        }
        _running = false;
        auto sent = ReadBagiCiPut(*answer);
        if (sent) {
            // Also after a cancel that came too late: the builds hold it
            Record(sent->build);
        } else if (_cancelled) {
            return std::unexpected(String(kCancelled));
        }
        return sent;
    }

    Optional<std::expected<BagiCiSent, String>> ProjectSend::PollReading() {
        if (_cancelled) {
            _running = false;
            return std::unexpected(String(kCancelled));
        }
        Optional<Vector<ProjectFingerprint>> read = _reading.Poll();
        if (!read) {
            return std::nullopt;
        }
        ProjectFingerprint& files = read->front();
        if (!files.error.empty()) {
            // The program may send it all the same, and says why when it cannot
            LOG_WARNING("Projects: what '{}' holds cannot be told: {}", _folder.View(), files.error);
        }
        _files = std::move(files.files);
        if (auto started = _runner->Start(BuildBagiCiPut(_program, {.kind = BagiCiKinds::project, .paths = {String(_folder.View())}, .note = _note})); !started) {
            _running = false;
            return std::unexpected(std::move(started.error()));
        }
        return std::nullopt;
    }

    void ProjectSend::Record(const BagiCiBuild& build) {
        const ProjectBuildRecord record{build.project, build.id, build.sha256, build.machine, build.madeAt, _files.fingerprint, _files.stamp};
        if (const auto recorded = _library.RecordBuild(_folder, record); !recorded) {
            // The project is sent all the same
            LOG_WARNING("Projects: what '{}' was sent as is not kept: {}", _folder.View(), recorded.error());
        }
    }

    void ProjectSend::Cancel() {
        if (!_running) {
            return;
        }
        _cancelled = true;
        if (_runner->IsRunning()) {
            _runner->Cancel();
        } else {
            _reading.Cancel();
        }
    }

}  // namespace BECore
