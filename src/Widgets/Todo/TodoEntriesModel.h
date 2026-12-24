#pragma once

#include <BECore/File/Path.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <BECore/Widgets/PanelAssets/PanelElements.h>
#include <Widgets/PanelAssets/IPanelModel.h>
#include <Widgets/Todo/TodoChangeSignal.h>
#include <Widgets/Todo/TodoSelectionWatch.h>
#include <Widgets/Todo/TodoSession.h>
#include <cstdint>

namespace BECore {

    /// The seconds between two polls of the store while the Entries tab's panel is open and nothing told it the store moved
    inline constexpr double kTodoPollSeconds = 30.0;

    /// The least time between two polls, whatever asked for them: a burst of changes of the signal file is one request
    inline constexpr double kTodoMinPollGapSeconds = 2.0;

    /// A row of the list of entries
    struct TodoEntryRow {
        BE_CLASS(TodoEntryRow)

        BE_REFLECT_FIELD String id;
        BE_REFLECT_FIELD String title;
        BE_REFLECT_FIELD String area;
        /// The status, the priority when there is one, and `inbox` for an entry nobody has looked at yet
        BE_REFLECT_FIELD String status;
        BE_REFLECT_FIELD PanelTextStyle style = PanelTextStyle::Normal;
        BE_REFLECT_FIELD bool selected = false;
    };

    /// An entry another entry waits for or blocks
    struct TodoLinkRow {
        BE_CLASS(TodoLinkRow)

        BE_REFLECT_FIELD String id;
        BE_REFLECT_FIELD String status;
        BE_REFLECT_FIELD String title;
        /// The entry is in the list, so the button may select it
        BE_REFLECT_FIELD bool canOpen = false;
    };

    /// A line of an entry's history
    struct TodoHistoryRow {
        BE_CLASS(TodoHistoryRow)

        BE_REFLECT_FIELD String time;
        BE_REFLECT_FIELD String actor;
        BE_REFLECT_FIELD String kind;
        BE_REFLECT_FIELD String text;
    };

    /**
     * @brief What the Entries tab of `TodoPanel.xml` binds to: the filters, the list and the card of the selected entry
     *
     * `search`, `mine`, `status`, `areaFilter`, `tag` and `aboutHere` are written by the controls and read again in each `Update`; everything else is
     * written by the model, and only when what it shows moved. The flags (`hasRows`, `hasCard`, ...) exist because a condition of the asset reads a bool,
     * not whether a text is empty.
     */
    struct TodoEntriesView {
        BE_CLASS(TodoEntriesView)

        BE_REFLECT_FIELD String search;
        BE_REFLECT_FIELD bool mine = false;
        /// One of `statusItems`
        BE_REFLECT_FIELD String status;
        /// One of `areaItems`; the first is every area
        BE_REFLECT_FIELD String areaFilter;
        /// One of `tagItems`; the first is every tag
        BE_REFLECT_FIELD String tag;
        /// Only entries whose context names the selected node or asset; the model clears it while neither is known
        BE_REFLECT_FIELD bool aboutHere = false;

        BE_REFLECT_FIELD Vector<String> statusItems;
        BE_REFLECT_FIELD Vector<String> areaItems;
        BE_REFLECT_FIELD Vector<String> tagItems;
        BE_REFLECT_FIELD Vector<TodoEntryRow> rows;
        /// `N of M`: the rows shown and the entries the store sent
        BE_REFLECT_FIELD String countText;
        /// Why the list is empty; empty while there are rows
        BE_REFLECT_FIELD String emptyText;
        BE_REFLECT_FIELD bool hasRows = false;
        BE_REFLECT_FIELD bool hasAbout = false;
        /// What `aboutHere` matches: `node <path>`, `asset <path>` or both; empty when neither is known
        BE_REFLECT_FIELD String aboutText;

        BE_REFLECT_FIELD bool hasCard = false;
        BE_REFLECT_FIELD String cardId;
        BE_REFLECT_FIELD String cardTitle;
        BE_REFLECT_FIELD String cardFacts;
        BE_REFLECT_FIELD String cardTags;
        BE_REFLECT_FIELD String cardNote;
        BE_REFLECT_FIELD bool hasNote = false;
        BE_REFLECT_FIELD String cardBody;
        /// The stored compact JSON text of the entry's `context`
        BE_REFLECT_FIELD String cardContext;
        BE_REFLECT_FIELD bool hasContext = false;
        BE_REFLECT_FIELD Vector<TodoLinkRow> blockedBy;
        BE_REFLECT_FIELD Vector<TodoLinkRow> blocks;
        BE_REFLECT_FIELD bool hasBlockedBy = false;
        BE_REFLECT_FIELD bool hasBlocks = false;
        /// Newest first
        BE_REFLECT_FIELD Vector<TodoHistoryRow> history;
        /// While the history loads, or why it is not available; empty when the rows are the answer
        BE_REFLECT_FIELD String historyText;
        BE_REFLECT_FIELD bool hasHistoryText = false;
        /// The selected entry left the list (the store closed or deleted it); empty otherwise
        BE_REFLECT_FIELD String goneText;
        BE_REFLECT_FIELD bool hasGone = false;
        BE_REFLECT_FIELD bool canOpenDashboard = false;
        /// A page that could not be opened, until the next command
        BE_REFLECT_FIELD String notice;
        BE_REFLECT_FIELD bool hasNotice = false;
    };

    /**
     * @brief The model of the Entries tab: the list the store holds, its filters, the card of one entry and the history, over `TodoSession`
     *
     * Reads what the session holds (`GetEntries()` carries the bodies, so a card needs no request) and asks it for two things: the history of the
     * selected entry (`RequestEvents`, once per selection and again when the entry's `version` moved; a failed read is not asked again by itself) and,
     * while the panel is open and the session is Ready or Offline, a `Poll()` every kTodoPollSeconds, or at once (not oftener than
     * kTodoMinPollGapSeconds) when the signal file of the todo tools changed. The tab writes nothing to the store.
     *
     * The rows are rebuilt only when a key moved: the session's version, state and sign-in name, a filter, the selection watch's version, the person's
     * selection of a row. A settled frame calls no request and allocates nothing.
     *
     * Commands (`EditorCommandIds`, run only while the panel is open): `todo.entries.select` (the entry's id; an unknown id does nothing),
     * `todo.entries.clearFilters`, `todo.entries.openDashboard` and `todo.entries.startAgent` (no argument: it emits `TodoStartAgentRequestEvent` for the
     * selected entry, only while the card shows one; the Terminal answers it, and the tab still writes nothing). The tab's refresh button is `todo.refresh`, which `TodoPanelModel` answers.
     */
    class TodoEntriesModel : public IPanelModel {
        BE_CLASS(TodoEntriesModel)
    public:
        TodoEntriesModel() = default;

        void Initialize() override;
        [[nodiscard]] TypedRef GetObject() override;
        void Update() override;
        void OnOpenChanged(bool open) override;
        bool RunCommand(StringView id, StringView argument) override;

        /// The clock of the poll, in seconds; a test sets its own
        using ClockFn = double (*)();
        void SetClock(ClockFn clock);

        /// The signal file of the todo tools instead of the one `ResolveTodoChangedPath` finds; before Initialize
        void SetChangedFile(Path file);

        /// Opens a web page; returns a sentence when it could not, empty when it did. The default is `SDL_OpenURL`
        using UrlOpener = String (*)(StringView url);
        void SetUrlOpener(UrlOpener opener);

        [[nodiscard]] const TodoEntriesView& GetView() const {
            return _view;
        }

        /// How many times the rows were made anew: a test's way to see that a settled frame rebuilt nothing
        [[nodiscard]] uint32_t GetRowRebuilds() const {
            return _rowRebuilds;
        }

    private:
        [[nodiscard]] double Now() const;

        /// The filter fields as the controls wrote them; true when one differs from the last seen
        [[nodiscard]] bool TakeFilterChanges();
        void RebuildItems();
        void RebuildRows();
        void RebuildCard();
        void RebuildHistory();
        [[nodiscard]] const TodoEntry* FindEntry(StringView id) const;
        /// The selected entry, null when there is none. It is asked for every frame, so it is searched for only after its place moved
        [[nodiscard]] const TodoEntry* FindSelected();
        void AskForHistory();
        void PollWhenDue();

        void Select(StringView id);
        void ClearFilters();
        void OpenDashboard();
        void StartAgent();

        TodoEntriesView _view;
        TodoSelectionWatch _watch;
        TodoChangeSignal _signal;
        Path _changedFile;
        bool _changedFileSet = false;
        ClockFn _clock = nullptr;
        UrlOpener _opener = nullptr;
        bool _open = false;

        /// The entry the card shows; it survives a rebuild and is dropped when the session no longer holds it
        String _selectedId;
        /// Where FindSelected() last found it in the session's entries
        size_t _selectedIndex = 0;
        /// The person selected a row (again): the history is asked for even when a failed read of the same version is there
        bool _historyWanted = false;

        // What the rows were made from
        bool _dirty = true;
        uint32_t _seenSessionVersion = 0;
        TodoState _seenState = TodoState::NoSignIn;
        String _seenPerson;
        String _seenSearch;
        String _seenStatus;
        String _seenArea;
        String _seenTag;
        bool _seenMine = false;
        bool _seenAbout = false;
        uint32_t _seenWatchVersion = 0;
        uint32_t _rowRebuilds = 0;
        Vector<uint32_t> _shown;

        // What the history was made from
        bool _historyDirty = true;
        TodoEventsState _seenEventsState = TodoEventsState::None;
        String _seenEventsId;
        String _seenEventsText;

        // The poll
        double _lastPoll = 0.0;
        bool _signalPending = false;
    };

}  // namespace BECore
