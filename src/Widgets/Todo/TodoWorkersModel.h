#pragma once

#include <BECore/File/Path.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <BECore/Widgets/PanelAssets/PanelElements.h>
#include <Widgets/PanelAssets/IPanelModel.h>
#include <Widgets/Todo/TodoChangeSignal.h>
#include <Widgets/Todo/TodoWorkersJson.h>
#include <Widgets/Todo/TodoWorkersSource.h>
#include <cstdint>

namespace BECore {

    /// The seconds between two reads while the Workers tab is shown and nothing told it the workers moved
    inline constexpr double kTodoWorkersPollSeconds = 60.0;

    /// The least time between two reads that the signal file asks for: a burst of changes is one read (a read costs a child and a request to the store)
    inline constexpr double kTodoWorkersMinGapSeconds = 5.0;

    /// A row of the table of workers; every text is made when an answer arrived, never per frame
    struct TodoWorkerRow {
        BE_CLASS(TodoWorkerRow)

        BE_REFLECT_FIELD String name;
        /// `running`, `waiting`, `limited`, `stopped` or `idle` (the CLI's own order of tests)
        BE_REFLECT_FIELD String state;
        BE_REFLECT_FIELD PanelTextStyle style = PanelTextStyle::Normal;
        /// The id of the entry the worker holds; empty for none
        BE_REFLECT_FIELD String entry;
        /// The entry's title, status and the detail of its progress; empty parts are left out (the title and the status need `--store`)
        BE_REFLECT_FIELD String entryTip;
        BE_REFLECT_FIELD String progress;
        /// How many entries wait in the queue and the first one's id
        BE_REFLECT_FIELD String queue;
        /// The whole queue (the first kMaxTodoWorkerQueue ids)
        BE_REFLECT_FIELD String queueTip;
        /// All-time tokens and, in brackets, those of the last minutes
        BE_REFLECT_FIELD String tokens;
        /// The branch and commit of the worker's checkout and a mark when it has uncommitted changes
        BE_REFLECT_FIELD String tooltip;
    };

    /**
     * @brief What the Workers tab of `TodoPanel.xml` binds to
     *
     * `shown` is written by the tab (`PanelTab::selectedBind`) and cleared by the model when the panel closes, since a tab that is not drawn writes
     * nothing; everything else is written by the model, and only when an answer or a read changed it.
     */
    struct TodoWorkersView {
        BE_CLASS(TodoWorkersView)

        /// A `tools/todo/worker.py` lies beside the engine: the tab's `visible`
        BE_REFLECT_FIELD bool available = false;
        BE_REFLECT_FIELD bool shown = false;
        BE_REFLECT_FIELD String summaryText;
        /// Why titles and progress are missing, when the CLI's `store` is not `ok`
        BE_REFLECT_FIELD String storeNote;
        BE_REFLECT_FIELD bool hasStoreNote = false;
        /// `Reading the workers...` while a child runs, else `Read at HH:MM:SS` (the time of the rows shown)
        BE_REFLECT_FIELD String statusText;
        /// The last read failed; the rows of the read before stay
        BE_REFLECT_FIELD String errorText;
        BE_REFLECT_FIELD bool hasError = false;
        /// Why the table is empty; empty while there are rows
        BE_REFLECT_FIELD String emptyText;
        BE_REFLECT_FIELD bool hasRows = false;
        BE_REFLECT_FIELD Vector<TodoWorkerRow> rows;
    };

    /**
     * @brief The model of the Workers tab: the table of `worker.py list --json --store --usage` over an `ITodoWorkersSource`
     *
     * Read-only: the only thing it starts is that one child, one at a time. It asks only while the panel is open, the source is available and the
     * tab is shown: at once when the tab is first shown, again when the signal file of the todo tools changed (not oftener than
     * kTodoWorkersMinGapSeconds), kTodoWorkersPollSeconds after the last answer and on `todo.workers.refresh` (which skips the gap). Hiding the tab or
     * closing the panel ends a running child, and the tab asks again when it is shown. A failed read keeps the rows of the one before and says why.
     * Rows and texts are made again only when an answer arrived: a settled frame calls nothing and allocates nothing. The output of the child is
     * never logged.
     */
    class TodoWorkersModel : public IPanelModel {
        BE_CLASS(TodoWorkersModel)
    public:
        TodoWorkersModel() = default;

        void Initialize() override;
        [[nodiscard]] TypedRef GetObject() override;
        void Update() override;
        void OnOpenChanged(bool open) override;
        bool RunCommand(StringView id, StringView argument) override;

        /// The clock of the timing, in seconds; a test sets its own
        using ClockFn = double (*)();
        void SetClock(ClockFn clock);

        /// The signal file of the todo tools instead of the one `ResolveTodoChangedFile` finds; before Initialize
        void SetChangedFile(Path file);

        /// The reader instead of the desktop one made in Initialize; before Initialize
        void SetSource(UniquePtr<ITodoWorkersSource> source);

        [[nodiscard]] const TodoWorkersView& GetView() const {
            return _view;
        }

        /// How many times the rows were made anew: a test's way to see that a settled frame rebuilt nothing
        [[nodiscard]] uint32_t GetRowRebuilds() const {
            return _rowRebuilds;
        }

    private:
        [[nodiscard]] double Now() const;
        void StartRead(double now);
        void TakeAnswer(double now);
        void CancelRead();
        void ShowError(const String& sentence);
        void ShowList(const TodoWorkersList& list);

        TodoWorkersView _view;
        UniquePtr<ITodoWorkersSource> _source;
        TodoChangeSignal _signal;
        Path _changedFile;
        bool _changedFileSet = false;
        ClockFn _clock = nullptr;
        bool _open = false;
        /// The tab was shown in the last `Update` that looked
        bool _wasShown = false;

        bool _reading = false;
        /// The next frame that may ask does, whatever the gap and the poll: the first time, after a refresh, after a cancelled read
        bool _askNow = true;
        bool _signalPending = false;
        bool _hasRead = false;
        double _lastAsk = 0.0;
        double _lastRead = 0.0;
        /// The status line of the rows now shown, put back when a read is cancelled
        String _readAtText;
        uint32_t _rowRebuilds = 0;
    };

}  // namespace BECore
