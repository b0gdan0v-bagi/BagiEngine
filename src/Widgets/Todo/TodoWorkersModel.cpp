#include "TodoWorkersModel.h"

#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Logger/LogTime.h>
#include <Generated/TodoWorkersModel.gen.hpp>
#include <Widgets/EditorLayout/EditorCommands.h>

namespace BECore {

    namespace {

        constexpr StringView kReading = "Reading the workers...";
        constexpr StringView kStoreOff = "The store is off here (this checkout has no token): titles and progress are missing";
        constexpr StringView kListSeparator = ", ";
        constexpr StringView kNothingRead = "No workers read yet";
        constexpr StringView kNoWorkers = "No worker folders next to this checkout";

        PanelTextStyle StyleOf(TodoWorkerState state) {
            switch (state) {
                case TodoWorkerState::Running:
                    return PanelTextStyle::Success;
                case TodoWorkerState::Waiting:
                    return PanelTextStyle::Warning;
                case TodoWorkerState::Limited:
                    return PanelTextStyle::Error;
                case TodoWorkerState::Stopped:
                case TodoWorkerState::Idle:
                    return PanelTextStyle::Disabled;
            }
            return PanelTextStyle::Disabled;
        }

        /// A line is added to @p text after a line end, when @p text already has one
        void AddLine(String& text, StringView line) {
            if (line.empty()) {
                return;
            }
            if (!text.empty()) {
                text.push_back('\n');
            }
            text.append(line.data(), line.size());
        }

        String JoinQueue(const TodoWorker& worker) {
            String text;
            for (size_t i = 0; i < worker.queue.size(); ++i) {
                if (i > 0) {
                    text.append(kListSeparator.data(), kListSeparator.size());
                }
                text += worker.queue[i];
            }
            if (worker.queueCount > worker.queue.size()) {
                text += Format(" (+{} more)", worker.queueCount - worker.queue.size());
            }
            return text;
        }

        String TokensText(const TodoWorkerUsage& usage, int64_t recentMinutes) {
            if (!usage.total) {
                return String();
            }
            if (!usage.recent) {
                return FormatTodoTokens(*usage.total);
            }
            if (recentMinutes > 0) {
                return Format("{} ({} in {} min)", FormatTodoTokens(*usage.total), FormatTodoTokens(*usage.recent), recentMinutes);
            }
            return Format("{} ({} recent)", FormatTodoTokens(*usage.total), FormatTodoTokens(*usage.recent));
        }

        TodoWorkerRow MakeRow(const TodoWorker& worker, int64_t recentMinutes) {
            TodoWorkerRow row;
            row.name = worker.name;
            row.state = String(DescribeTodoWorkerState(worker.state));
            row.style = StyleOf(worker.state);
            row.entry = worker.entryId;
            AddLine(row.entryTip, worker.entryTitle);
            AddLine(row.entryTip, worker.entryStatus);
            AddLine(row.entryTip, worker.progressDetail);
            row.progress = worker.progressText;
            if (worker.queueCount > 0) {
                row.queue = worker.queue.empty() ? Format("{}", worker.queueCount) : Format("{}: {}", worker.queueCount, worker.queue.front());
                row.queueTip = JoinQueue(worker);
                if (worker.queuePaused) {
                    row.queueTip += " (paused)";
                }
            }
            row.tokens = TokensText(worker.usage, recentMinutes);
            if (!worker.branch.empty()) {
                AddLine(row.tooltip, worker.commit.empty() ? worker.branch : Format("{} at {}", worker.branch, worker.commit));
            }
            if (worker.dirty) {
                AddLine(row.tooltip, "uncommitted changes");
            }
            return row;
        }

        String SummaryText(const TodoWorkersList& list) {
            size_t running = 0;
            for (const TodoWorker& worker : list.workers) {
                running += worker.state == TodoWorkerState::Running ? 1 : 0;
            }
            String text = Format("Workers: {}, running: {}", list.workers.size(), running);
            const String tokens = TokensText(list.machineUsage, list.recentMinutes);
            if (!tokens.empty()) {
                text += Format(", tokens: {}", tokens);
            }
            return text;
        }

    }  // namespace

    void TodoWorkersModel::Initialize() {
        if (_source == nullptr) {
            _source = MakeDesktopTodoWorkersSource(CoreManager::GetFileSystem().GetMountLayers(MountPoints::config));
        }
        if (!_changedFileSet) {
            _changedFile = ResolveTodoChangedFile();
        }
        _signal.SetPath(_changedFile);
        _view.available = _source->IsAvailable();
        _view.emptyText = String(kNothingRead);
    }

    TypedRef TodoWorkersModel::GetObject() {
        return TypedRef::Of(_view);
    }

    void TodoWorkersModel::SetClock(ClockFn clock) {
        _clock = clock;
    }

    void TodoWorkersModel::SetChangedFile(Path file) {
        _changedFile = std::move(file);
        _changedFileSet = true;
    }

    void TodoWorkersModel::SetSource(UniquePtr<ITodoWorkersSource> source) {
        _source = std::move(source);
    }

    double TodoWorkersModel::Now() const {
        return _clock != nullptr ? _clock() : TodoSteadySeconds();
    }

    void TodoWorkersModel::OnOpenChanged(bool open) {
        _open = open;
        if (!open) {
            // A tab that is not drawn writes nothing, so a flag left true would show the tab as selected when the panel opens again
            CancelRead();
            _view.shown = false;
            _wasShown = false;
            _signalPending = false;
        }
    }

    void TodoWorkersModel::CancelRead() {
        if (!_reading) {
            return;
        }
        _source->Cancel();
        _reading = false;
        // What the tab shows was read at an earlier time, or never; the next frame that may ask does
        _view.statusText = _readAtText;
        _askNow = true;
    }

    void TodoWorkersModel::StartRead(double now) {
        _askNow = false;
        _lastAsk = now;
        _signalPending = false;
        if (const auto started = _source->Start(); !started) {
            // A refusal is the answer: the next read waits for the poll, so a source that cannot start is not asked every frame
            _hasRead = true;
            _lastRead = now;
            ShowError(Format("The workers could not be read: {}", started.error()));
            return;
        }
        _reading = true;
        _view.statusText = String(kReading);
    }

    void TodoWorkersModel::ShowError(const String& sentence) {
        _view.errorText = sentence;
        _view.hasError = true;
        _view.statusText = _readAtText;
    }

    void TodoWorkersModel::TakeAnswer(double now) {
        Optional<std::expected<String, String>> answer = _source->TakeAnswer();
        if (!answer) {
            return;
        }
        _reading = false;
        _hasRead = true;
        _lastRead = now;
        if (!*answer) {
            ShowError(Format("The workers could not be read: {}", answer->error()));
            return;
        }
        const std::expected<TodoWorkersList, String> list = ParseTodoWorkers(**answer);
        if (!list) {
            ShowError(Format("The answer of the workers command could not be used: {}", list.error()));
            return;
        }
        ShowList(*list);
    }

    void TodoWorkersModel::ShowList(const TodoWorkersList& list) {
        ++_rowRebuilds;
        _view.rows.clear();
        for (const TodoWorker& worker : list.workers) {
            _view.rows.push_back(MakeRow(worker, list.recentMinutes));
        }
        _view.hasRows = !_view.rows.empty();
        _view.emptyText = String(_view.hasRows ? StringView() : kNoWorkers);
        _view.summaryText = SummaryText(list);
        _view.hasStoreNote = !list.store.empty() && list.store != "ok";
        _view.storeNote = _view.hasStoreNote ? (list.store == "off" ? String(kStoreOff) : Format("The store did not answer ({}): titles and progress are missing", list.store)) : String();
        _view.errorText.clear();
        _view.hasError = false;
        const LocalLogTime time = GetLocalLogTime();
        _readAtText = Format("Read at {:02}:{:02}:{:02}", time.tm.tm_hour, time.tm.tm_min, time.tm.tm_sec);
        _view.statusText = _readAtText;
    }

    // The signal file is looked at on every frame of a shown tab (it gates itself) so a change seen while a read runs is kept
    void TodoWorkersModel::Update() {
        if (_source == nullptr) {
            return;
        }
        _view.available = _source->IsAvailable();
        if (!_open) {
            return;
        }
        if (!_view.available || !_view.shown) {
            CancelRead();
            _wasShown = false;
            return;
        }
        const double now = Now();
        if (!_wasShown) {
            _wasShown = true;
            // What changed while the tab was hidden is read by the first ask or the poll
            _signal.SetPath(_changedFile);
            _signalPending = false;
        }
        _signalPending = _signal.Check(now) || _signalPending;
        if (_reading) {
            TakeAnswer(now);
            return;
        }
        const bool pollDue = _hasRead && now - _lastRead >= kTodoWorkersPollSeconds;
        const bool signalDue = _signalPending && now - _lastAsk >= kTodoWorkersMinGapSeconds;
        if (_askNow || pollDue || signalDue) {
            StartRead(now);
        }
    }

    bool TodoWorkersModel::RunCommand(StringView id, StringView /*argument*/) {
        const PoolString refresh = EditorCommandIds::kTodoWorkersRefresh;
        if (id != refresh.ToStringView()) {
            return false;
        }
        if (_open && !_reading) {
            _askNow = true;
        }
        return true;
    }

}  // namespace BECore
