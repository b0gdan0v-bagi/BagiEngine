#include "HistoryPanelModel.h"

#include <BECore/Control/ControlParams.h>
#include <BECore/Edit/CommandHistory.h>
#include <BECore/Logger/LogTime.h>
#include <Generated/HistoryPanelModel.gen.hpp>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorUndo.h>
#include <Widgets/Feedback/ProjectHistorySession.h>
#include <Widgets/PanelAssets/ViewField.h>
#include <chrono>

namespace BECore {

    namespace {

        constexpr StringView kStartLabel = "Before the oldest step";
        constexpr StringView kCurrentMark = "Current";
        constexpr StringView kUndoneMark = "Undone";

        constexpr StringView kRestoreChange = "Restored";
        constexpr StringView kRemoveChange = "Deleted";
        constexpr StringView kLeftChange = "Left as it is";
        constexpr int kTmYearBase = 1900;

        String FormatPointTime(int64_t timeMs) {
            const std::chrono::system_clock::time_point moment{std::chrono::duration_cast<std::chrono::system_clock::duration>(std::chrono::milliseconds(timeMs))};
            const std::tm tm = MakeLocalLogTime(moment, GetLogUtcOffset()).tm;
            return Format("{:04}-{:02}-{:02} {:02}:{:02}:{:02}", tm.tm_year + kTmYearBase, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec);
        }

    }  // namespace

    TypedRef HistoryPanelModel::GetObject() {
        return TypedRef::Of(_view);
    }

    void HistoryPanelModel::Update() {
        const EditorUndoRegistry& registry = EditorUndoRegistry::GetInstance();
        const IUndoTarget& target = registry.GetTarget();
        if (registry.Revision() != _builtTarget || target.GetHistory().Version() != _builtVersion || target.TakesSteps() != _builtTakesSteps ||
            target.GetDocumentName() != StringView(_builtDocument)) {
            RebuildView(target);
            _builtTarget = registry.Revision();
        }
        UpdateFiles();
    }

    bool HistoryPanelModel::RunCommand(StringView id, StringView argument) {
        if (id == EditorCommandIds::kHistoryRestore.View()) {
            if (const Optional<uint64_t> point = StringUtils::ParseNumber<uint64_t>(argument)) {
                Ask(*point);
            }
            return true;
        }
        if (id == EditorCommandIds::kHistoryRestoreConfirm.View()) {
            if (_view.asking && _view.canConfirm) {
                Restore({});
            }
            return true;
        }
        if (id == EditorCommandIds::kHistoryRestoreFile.View()) {
            const auto listed = eastl::find_if(_view.changes.begin(), _view.changes.end(), [argument](const HistoryFileRow& row) { return StringView(row.path) == argument; });
            if (_view.asking && listed != _view.changes.end() && listed->canRestore) {
                const Array<String, 1> paths{listed->path};
                Restore({paths.data(), paths.size()});
            }
            return true;
        }
        if (id == EditorCommandIds::kHistoryRestoreCancel.View()) {
            CloseQuestion();
            return true;
        }
        if (id != EditorCommandIds::kHistoryJump.View()) {
            return false;
        }
        if (const Optional<size_t> position = StringUtils::ParseNumber<size_t>(argument)) {
            EditorUndoRegistry::GetInstance().GetTarget().JumpTo(*position);
        }
        return true;
    }

    void HistoryPanelModel::UpdateFiles() {
        const ProjectHistorySession& session = ProjectHistorySession::GetInstance();
        const StringView block = session.FindRestoreBlock();
        if (session.Revision() == _builtRevision && block.data() == _builtBlock.data() && block.size() == _builtBlock.size()) {
            return;
        }
        if (session.Revision() != _builtRevision && session.FindHistory() == nullptr) {
            CloseQuestion();
        }
        _builtRevision = session.Revision();
        _builtBlock = block;
        RebuildPoints();
    }

    void HistoryPanelModel::RebuildPoints() {
        const ProjectHistorySession& session = ProjectHistorySession::GetInstance();
        const ProjectHistory* const history = session.FindHistory();
        _view.hasHistory = history != nullptr;
        SetIfChanged(_view.filesOff, _view.hasHistory ? StringView{} : session.GetOffReason());
        SetIfChanged(_view.blocked, _view.hasHistory ? _builtBlock : StringView{});
        _view.isBlocked = !_view.blocked.empty();
        SetIfChanged(_view.captureProblem, session.GetCaptureProblem());
        _view.hasCaptureProblem = !_view.captureProblem.empty();
        _view.points.clear();
        if (history != nullptr) {
            const auto points = history->Points();
            if (!points) {
                SetOutcome(points.error());
            } else {
                _view.points.reserve(points->size());
                for (const ProjectPoint& point : *points) {
                    HistoryPointRow& row = _view.points.emplace_back();
                    AppendFormat(row.point, "{}", point.number);
                    row.time = FormatPointTime(point.timeMs);
                    SetIfChanged(row.author, point.author);
                    SetIfChanged(row.label, point.label);
                    AppendFormat(row.files, "{}", point.added.size() + point.changed.size() + point.removed.size());
                    row.canRestore = !_view.isBlocked;
                }
            }
        }
        _view.hasPoints = !_view.points.empty();
    }

    void HistoryPanelModel::Ask(uint64_t point) {
        CloseQuestion();
        SetOutcome({});
        ProjectHistorySession& session = ProjectHistorySession::GetInstance();
        const auto preview = session.PreviewRestore(point);
        if (!preview) {
            SetOutcome(preview.error().message);
            return;
        }
        const Optional<ControlError> refusal = session.FindRestoreRefusal();
        _view.isRefused = refusal.has_value();
        if (refusal) {
            SetIfChanged(_view.refusal, refusal->message);
        }
        const auto add = [this](const Vector<String>& paths, StringView change, bool restorable) {
            for (const String& path : paths) {
                HistoryFileRow& row = _view.changes.emplace_back();
                row.path = path;
                SetIfChanged(row.name, ShownClientText(path));
                SetIfChanged(row.change, change);
                row.canRestore = restorable && !_view.isRefused;
            }
        };
        add(preview->written, kRestoreChange, true);
        add(preview->removed, kRemoveChange, true);
        add(preview->left, kLeftChange, false);
        _view.hasChanges = !_view.changes.empty();
        _view.canConfirm = !_view.isRefused && !(preview->written.empty() && preview->removed.empty());
        if (_view.hasChanges) {
            AppendFormat(_view.question, "Restore point {}? The files as they are now stay a point.", point);
        } else {
            AppendFormat(_view.question, "The files are as point {} holds them.", point);
        }
        _asked = point;
        _view.asking = true;
    }

    void HistoryPanelModel::Restore(Span<const String> paths) {
        const uint64_t point = _asked;
        const auto restored = ProjectHistorySession::GetInstance().Restore(point, paths);
        CloseQuestion();
        if (!restored) {
            SetOutcome(restored.error().message);
            return;
        }
        String outcome = "Restored point {}: files written {}, deleted {}, left as they are {}"_format(point, restored->written.size(), restored->removed.size(), restored->left.size());
        SetOutcome(outcome);
    }

    void HistoryPanelModel::CloseQuestion() {
        _view.asking = false;
        _view.question.clear();
        _view.changes.clear();
        _view.hasChanges = false;
        _view.refusal.clear();
        _view.isRefused = false;
        _view.canConfirm = false;
        _asked = 0;
    }

    void HistoryPanelModel::SetOutcome(StringView text) {
        SetIfChanged(_view.outcome, text);
        _view.hasOutcome = !_view.outcome.empty();
    }

    void HistoryPanelModel::RebuildView(const IUndoTarget& target) {
        const CommandHistory& steps = target.GetHistory();
        _builtVersion = steps.Version();
        _builtTakesSteps = target.TakesSteps();
        SetIfChanged(_builtDocument, target.GetDocumentName());

        _view.hasDocument = !_builtDocument.empty();
        _view.document.clear();
        if (_view.hasDocument) {
            AppendFormat(_view.document, "Steps of {}", _builtDocument);
        }
        const size_t count = steps.GetStepCount();
        _view.hasRows = count > 0;
        _view.rows.resize(count > 0 ? count + 1 : 0);
        for (size_t position = 0; position < _view.rows.size(); ++position) {
            HistoryRow& row = _view.rows[position];
            const bool isCurrent = position == steps.GetPosition();
            const bool isUndone = position > steps.GetPosition();
            SetIfChanged(row.label, position == 0 ? kStartLabel : steps.GetLabel(position - 1));
            SetIfChanged(row.mark, isCurrent ? kCurrentMark : (isUndone ? kUndoneMark : StringView{}));
            row.position.clear();
            AppendFormat(row.position, "{}", position);
            row.canJump = !isCurrent && _builtTakesSteps;
            row.style = isUndone ? PanelTextStyle::Disabled : PanelTextStyle::Normal;
        }
    }

}  // namespace BECore
