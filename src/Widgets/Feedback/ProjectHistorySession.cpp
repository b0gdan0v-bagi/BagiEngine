#include "ProjectHistorySession.h"

#include <BECore/Control/ControlClient.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/ProjectFolder.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/SceneControlGroup.h>
#include <Events/ConfigEvents.h>
#include <Widgets/EditorLayout/PageLeaveGuard.h>
#include <Widgets/Feedback/ControlClientLabel.h>
#include <Widgets/Feedback/ProjectRestoreFollow.h>
#include <Widgets/Feedback/ToastEvents.h>
#include <Widgets/RemoteEditor/RemoteSessionRegistry.h>

namespace BECore {

    namespace {

        constexpr StringView kOpenedLabel = "Opened";
        constexpr StringView kOutsideLabel = "Changed outside the editor";
        constexpr StringView kSavedLabel = "Saved";
        /// How many entries the line of a capture problem names before it counts the rest
        constexpr size_t kNamedLeftOut = 2;
        constexpr StringView kUnsavedSceneMessage = "unsaved changes would be written over the restored files by the next save: save or undo them first";

        /// Content older than this editor writes is migrated as at the open of the project; content it cannot read is the error
        std::expected<void, String> BringContentUpToDate(const Path& folder) {
            const auto manifest = ReadProjectManifest(folder);
            if (!manifest) {
                return std::unexpected(manifest.error());
            }
            const ProjectContentVersions found = ReadProjectContentVersions(folder, *manifest);
            if (found.newest > kContentVersion) {
                return std::unexpected(Format("it holds content of version {}, newer than this editor reads ({})", found.newest, kContentVersion));
            }
            if (found.oldest >= kContentVersion) {
                return {};
            }
            return MigrateProjectContent(folder, folder / kProjectBackupFolder / "content-{}"_format(found.oldest));
        }

        /// Nothing is recorded for a restore no client asked for (ControlService::ReportFileTouch)
        void ReportRestored(ControlService& service, const Vector<String>& written, const Vector<String>& removed) {
            for (const String& path : written) {
                service.ReportFileTouch(path);
            }
            for (const String& path : removed) {
                service.ReportFileTouch(path, ControlFileChange::PastUndo);
            }
        }

        /// The answer to a restore of @p point the editor could not take, the files put back to point @p before when @p undone
        ControlError RefusedRestore(uint64_t point, uint64_t before, bool undone, StringView why) {
            return MakeControlError(ProjectHistoryErrors::kRestoreFailed, undone ? "nothing was restored from point {}: {}"_format(point, why)
                                                                                 : "point {} is restored and cannot be read: {}; the files as they were are in point {}"_format(point, why, before));
        }

        String JoinIds(const Vector<String>& ids) {
            String joined;
            for (const String& id : ids) {
                if (!joined.empty()) {
                    joined.append(", ");
                }
                joined.append(id);
            }
            return joined;
        }

        String DescribeLeftOut(const Vector<String>& leftOut) {
            String line;
            if (leftOut.empty()) {
                return line;
            }
            line = "Not in restore points, cannot be read: ";
            for (size_t i = 0; i < leftOut.size() && i < kNamedLeftOut; ++i) {
                if (i > 0) {
                    line.append(", ");
                }
                line.append(ShownClientText(leftOut[i]));
            }
            if (leftOut.size() > kNamedLeftOut) {
                AppendFormat(line, " (+{} more)", leftOut.size() - kNamedLeftOut);
            }
            return line;
        }

    }  // namespace

    void ProjectHistorySession::Connect(ControlService& service, const FileSystem& files, ProjectHistoryLimits limits) {
        Reset();
        if (files.GetProjectFolder().Empty()) {
            _offReason = "No project folder is open; an app with sources keeps its history in git";
            return;
        }
        if (!files.GetContentOverlay().Empty()) {
            _offReason = "The editor writes into a content overlay (--content-overlay), which the history does not follow";
            return;
        }
        _offReason.clear();
        _service = &service;
        _folder = files.GetProjectFolder();
        _history.emplace(_folder, limits);
        Capture({}, kOpenedLabel);
        Subscribe<ConfigEvents::ConfigChangedEvent, &ProjectHistorySession::OnConfigChanged>(this);
        service.SetActingCallWatch({[this] {
                                        ++_actingCalls;
                                        CaptureOutsideChanges();
                                    },
                                    [this](const ControlClient& client, StringView method, JsonView params) {
                                        if (_actingCalls > 0) {
                                            --_actingCalls;
                                        }
                                        Array<char, kControlClientLabelSize> buffer{};
                                        const Optional<String> path = GetParamString(params, "path");
                                        const String label = path ? "{} {}"_format(method, ShownClientText(*path)) : String(method);
                                        Capture(ControlClientLabel(&client, buffer), label);
                                        _saveSeen = false;  // what the call saved is in its point
                                    }});
    }

    void ProjectHistorySession::Reset() {
        if (_service != nullptr) {
            _service->SetActingCallWatch({});
            _service = nullptr;
        }
        UnsubscribeAll();
        _history.reset();
        _folder = {};
        _offReason = "The editor is not running";
        _captureProblem.clear();
        _actingCalls = 0;
        _saveSeen = false;
        ++_revision;
    }

    void ProjectHistorySession::Update() {
        if (_saveSeen && _actingCalls == 0) {
            _saveSeen = false;
            Capture({}, kSavedLabel);
        }
    }

    std::expected<Optional<uint64_t>, String> ProjectHistorySession::Capture(StringView author, StringView label) {
        if (!_history) {
            return Optional<uint64_t>();
        }
        auto made = _history->Capture(author, label);
        if (!made) {
            LOG_WARNING("Project history: no restore point: {}", made.error());
            SetCaptureProblem("No restore point: {}"_format(made.error()));
            return made;
        }
        if (*made) {
            ++_revision;
        }
        NoteLeftOut();
        return made;
    }

    void ProjectHistorySession::NoteLeftOut() {
        SetCaptureProblem(DescribeLeftOut(_history->LeftOut()));
    }

    void ProjectHistorySession::SetCaptureProblem(String problem) {
        // A toast shows one line, and a name or an error may hold a break
        for (char& c : problem) {
            if (c == '\n' || c == '\r') {
                c = ' ';
            }
        }
        if (problem == _captureProblem) {
            return;
        }
        const bool started = _captureProblem.empty();
        _captureProblem = std::move(problem);
        ++_revision;
        if (started) {
            EditorToastEvent::Emit(ToastLevel::Warning, StringView(_captureProblem));
        }
    }

    void ProjectHistorySession::CaptureOutsideChanges() {
        // A save of this frame that Update() has not come to is still the person's
        Capture({}, std::exchange(_saveSeen, false) ? kSavedLabel : kOutsideLabel);
    }

    void ProjectHistorySession::KeepNow(StringView label) {
        if (!_history) {
            return;
        }
        if (_actingCalls == 0) {
            CaptureOutsideChanges();
            return;
        }
        Array<char, kControlClientLabelSize> buffer{};
        const ControlClient* const client = _service->GetCurrentClient();
        Capture(client != nullptr ? ControlClientLabel(client, buffer) : StringView{}, label);
        _saveSeen = false;  // what was saved by now is in the point
    }

    void ProjectHistorySession::OnConfigChanged(const ConfigEvents::ConfigChangedEvent& event) {
        if (event.cause == ConfigEvents::ConfigChangeCause::Saved) {
            _saveSeen = true;
        }
    }

    Optional<ProjectHistorySession::RestoreBlock> ProjectHistorySession::FindStateBlock() const {
        if (!_history) {
            return RestoreBlock{ProjectHistoryErrors::kNoHistory, _offReason};
        }
        if (!CoreManager::GetPlaySession().IsEditing()) {
            return RestoreBlock{ProjectHistoryErrors::kRestoreBlocked, "the app plays: stop it, then restore"};
        }
        if (RemoteSessionRegistry::GetInstance().GetRemote() != nullptr) {
            return RestoreBlock{ProjectHistoryErrors::kRestoreBlocked, "the editor is attached to a running program: detach, then restore"};
        }
        if (CoreManager::GetSceneEditHistory().GetOpenGroup() != nullptr) {
            return RestoreBlock{SceneControlErrors::kEditOpen, "an edit group is open: commit it or roll it back, then restore"};
        }
        return std::nullopt;
    }

    StringView ProjectHistorySession::FindRestoreBlock() const {
        if (const Optional<RestoreBlock> block = FindStateBlock()) {
            return block->message;
        }
        return CoreManager::GetSceneEditHistory().IsDirty() ? kUnsavedSceneMessage : StringView{};
    }

    Optional<ControlError> ProjectHistorySession::FindRestoreRefusal() const {
        if (const Optional<RestoreBlock> block = FindStateBlock()) {
            return MakeControlError(block->code, String(block->message));
        }
        const SceneEditHistory& history = CoreManager::GetSceneEditHistory();
        if (const Vector<String> unsaved = GetUnsavedEditIds(CoreManager::GetEditorDocuments(), history.IsDirty()); !unsaved.empty()) {
            return MakeControlError(ProjectHistoryErrors::kUnsavedChanges, "{} ({})"_format(kUnsavedSceneMessage, JoinIds(unsaved)));
        }
        return std::nullopt;
    }

    std::expected<ProjectRestore, ControlError> ProjectHistorySession::PreviewRestore(uint64_t point) {
        if (!_history) {
            return std::unexpected(MakeControlError(ProjectHistoryErrors::kNoHistory, String(_offReason)));
        }
        CaptureOutsideChanges();
        auto preview = _history->Preview(point);
        if (!preview) {
            return std::unexpected(MakeControlError(ProjectHistoryErrors::kUnknownPoint, std::move(preview.error())));
        }
        return std::move(*preview);
    }

    std::expected<ProjectRestore, String> ProjectHistorySession::UndoRestore(uint64_t point, uint64_t before, StringView author) {
        auto undone = _history->Restore(before, {}, author, "Restore of point {} undone"_format(point));
        if (undone) {
            NoteLeftOut();
        }
        return undone;
    }

    std::expected<ProjectRestore, ControlError> ProjectHistorySession::Restore(uint64_t point, Span<const String> paths) {
        if (Optional<ControlError> refusal = FindRestoreRefusal()) {
            return std::unexpected(std::move(*refusal));
        }
        if (const auto found = _history->Point(point); !found) {
            return std::unexpected(MakeControlError(ProjectHistoryErrors::kUnknownPoint, found.error()));
        }
        Array<char, kControlClientLabelSize> buffer{};
        const ControlClient* const client = _service->GetCurrentClient();
        const StringView author = client != nullptr ? ControlClientLabel(client, buffer) : StringView{};
        auto restored = _history->Restore(point, paths, author, "Restored point {}"_format(point));
        ++_revision;  // it makes points of its own, also when it stops half way
        if (!restored) {
            // One that stopped half way has written some of its files
            if (const auto made = Capture(author, "Restore stopped"); made && *made) {
                if (const auto stopped = _history->Point(**made)) {
                    Vector<String> written = stopped->added;
                    written.insert(written.end(), stopped->changed.begin(), stopped->changed.end());
                    if (const auto taken = TakeInRestoredFiles(*_service, written, stopped->removed); !taken) {
                        LOG_WARNING("Project history: {}", taken.error());
                    }
                    ReportRestored(*_service, written, stopped->removed);
                }
            }
            return std::unexpected(MakeControlError(ProjectHistoryErrors::kRestoreFailed, std::move(restored.error())));
        }
        if (const auto current = BringContentUpToDate(_folder); !current) {
            const auto undone = UndoRestore(point, restored->before, author);
            return std::unexpected(RefusedRestore(point, restored->before, undone.has_value(), current.error()));
        }
        Capture(author, "Migrated point {}"_format(point));  // nothing new unless the content was older
        if (const auto taken = TakeInRestoredFiles(*_service, restored->written, restored->removed); !taken) {
            const auto undone = UndoRestore(point, restored->before, author);
            if (undone) {
                if (const auto back = TakeInRestoredFiles(*_service, undone->written, undone->removed); !back) {
                    LOG_WARNING("Project history: {}", back.error());
                }
            }
            _saveSeen = false;
            return std::unexpected(RefusedRestore(point, restored->before, undone.has_value(), taken.error()));
        }
        ReportRestored(*_service, restored->written, restored->removed);
        _saveSeen = false;
        return std::move(*restored);
    }

}  // namespace BECore
