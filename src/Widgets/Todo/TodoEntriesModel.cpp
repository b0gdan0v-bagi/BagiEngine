#include "TodoEntriesModel.h"

#include <Generated/TodoEntriesModel.gen.hpp>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/Todo/TodoEntryFilter.h>
#include <Widgets/Todo/TodoEvents.h>
#include <Widgets/Todo/TodoOpenUrl.h>
#include <Widgets/Todo/TodoText.h>

namespace BECore {

    namespace {

        constexpr StringView kAllAreas = "All areas";
        constexpr StringView kAnyTag = "Any tag";
        constexpr StringView kListSeparator = ", ";
        constexpr StringView kLoadingHistory = "Loading the history";
        constexpr StringView kBadAddress = "The store's address is not one the editor opens a page for";
        constexpr StringView kNodePrefix = "node ";
        constexpr StringView kAssetPrefix = "asset ";

        String Join(const Vector<String>& list) {
            String text;
            for (size_t i = 0; i < list.size(); ++i) {
                if (i > 0) {
                    text.append(kListSeparator.data(), kListSeparator.size());
                }
                text += list[i];
            }
            return text;
        }

        /// A filter item the list no longer offers goes back to the first item
        void KeepItem(String& field, const Vector<String>& items) {
            if (!items.empty() && !ContainsTodoString(items, field)) {
                field = items.front();
            }
        }

        void WriteRow(TodoEntryRow& row, const TodoEntry& entry, StringView selectedId) {
            row.id = entry.id;
            row.title = entry.title;
            row.area = entry.area;
            row.status = entry.status;
            if (!entry.priority.empty()) {
                row.status += ' ';
                row.status += entry.priority;
            }
            if (entry.inbox) {
                row.status += " inbox";
                row.style = PanelTextStyle::Warning;
            } else {
                row.style = entry.status == kTodoEntryStatusDeferred ? PanelTextStyle::Disabled : PanelTextStyle::Normal;
            }
            row.selected = entry.id == selectedId;
        }

        bool IsInList(const Vector<TodoEntry>& entries, StringView id) {
            for (const TodoEntry& entry : entries) {
                if (entry.id == id) {
                    return true;
                }
            }
            return false;
        }

        void WriteLinks(Vector<TodoLinkRow>& rows, const Vector<TodoLink>& links, const Vector<TodoEntry>& entries) {
            rows.resize(links.size());
            for (size_t i = 0; i < links.size(); ++i) {
                rows[i].id = links[i].id;
                rows[i].status = links[i].status;
                rows[i].title = links[i].title;
                rows[i].canOpen = IsInList(entries, links[i].id);
            }
        }

    }  // namespace

    void TodoEntriesModel::Initialize() {
        _watch.Start();
        if (!_changedFileSet) {
            _changedFile = ResolveTodoChangedFile();
        }
        _signal.SetPath(_changedFile);
        _dirty = true;
    }

    TypedRef TodoEntriesModel::GetObject() {
        return TypedRef::Of(_view);
    }

    void TodoEntriesModel::SetClock(ClockFn clock) {
        _clock = clock;
    }

    void TodoEntriesModel::SetChangedFile(Path file) {
        _changedFile = std::move(file);
        _changedFileSet = true;
    }

    void TodoEntriesModel::SetUrlOpener(UrlOpener opener) {
        _opener = opener;
    }

    double TodoEntriesModel::Now() const {
        return _clock != nullptr ? _clock() : TodoSteadySeconds();
    }

    void TodoEntriesModel::OnOpenChanged(bool open) {
        _open = open;
        if (!open) {
            return;
        }
        // Whatever changed while the panel was closed is read by the refresh `TodoPanelModel` makes on opening
        _signal.SetPath(_changedFile);
        _signalPending = false;
        _lastPoll = Now();
        _dirty = true;
        _historyWanted = !_selectedId.empty();
    }

    const TodoEntry* TodoEntriesModel::FindEntry(StringView id) const {
        if (id.empty()) {
            return nullptr;
        }
        for (const TodoEntry& entry : TodoSession::GetInstance().GetEntries()) {
            if (entry.id == id) {
                return &entry;
            }
        }
        return nullptr;
    }

    const TodoEntry* TodoEntriesModel::FindSelected() {
        const Vector<TodoEntry>& entries = TodoSession::GetInstance().GetEntries();
        if (_selectedIndex < entries.size() && entries[_selectedIndex].id == _selectedId) {
            return &entries[_selectedIndex];
        }
        const TodoEntry* entry = FindEntry(_selectedId);
        if (entry != nullptr) {
            _selectedIndex = static_cast<size_t>(entry - entries.data());
        }
        return entry;
    }

    bool TodoEntriesModel::TakeFilterChanges() {
        return _view.search != _seenSearch || _view.status != _seenStatus || _view.areaFilter != _seenArea || _view.tag != _seenTag || _view.mine != _seenMine || _view.aboutHere != _seenAbout;
    }

    void TodoEntriesModel::Update() {
        TodoSession& session = TodoSession::GetInstance();
        session.Update();
        _watch.Update();

        const bool sessionMoved = session.GetVersion() != _seenSessionVersion || session.GetState() != _seenState || StringView(_seenPerson) != session.GetPersonName();
        if (_dirty || sessionMoved || TakeFilterChanges() || _watch.GetVersion() != _seenWatchVersion) {
            RebuildItems();
            RebuildRows();
            RebuildCard();
            _dirty = false;
        }
        AskForHistory();
        PollWhenDue();
        if (_historyDirty || session.GetEventsState() != _seenEventsState || session.GetEventsId() != _seenEventsId || session.GetEventsText() != _seenEventsText) {
            RebuildHistory();
        }
    }

    void TodoEntriesModel::RebuildItems() {
        const TodoSession& session = TodoSession::GetInstance();
        if (_view.statusItems.empty()) {
            _view.statusItems = TodoStatusChoices();
        }
        _view.areaItems.clear();
        _view.areaItems.push_back(String(kAllAreas));
        for (const TodoArea& area : session.GetAreas()) {
            _view.areaItems.push_back(area.id);
        }
        _view.tagItems.clear();
        _view.tagItems.push_back(String(kAnyTag));
        for (String& tag : CollectTodoTags(session.GetEntries())) {
            _view.tagItems.push_back(std::move(tag));
        }
        KeepItem(_view.status, _view.statusItems);
        // Before the store has answered the lists are short of what it holds, which is no reason to drop a choice
        if (session.GetState() == TodoState::Ready) {
            KeepItem(_view.areaFilter, _view.areaItems);
            KeepItem(_view.tag, _view.tagItems);
        } else {
            if (_view.areaFilter.empty()) {
                _view.areaFilter = _view.areaItems.front();
            }
            if (_view.tag.empty()) {
                _view.tag = _view.tagItems.front();
            }
        }
    }

    void TodoEntriesModel::RebuildRows() {
        ++_rowRebuilds;
        const TodoSession& session = TodoSession::GetInstance();
        const Vector<TodoEntry>& entries = session.GetEntries();
        const String& node = _watch.GetNode();
        const String& asset = _watch.GetAsset();

        _view.hasAbout = !node.empty() || !asset.empty();
        // The box is disabled while nothing is known to match, so a tick left from before must not hide every row
        if (!_view.hasAbout) {
            _view.aboutHere = false;
        }
        _view.aboutText.clear();
        if (!node.empty()) {
            _view.aboutText = Format("{}{}", kNodePrefix, node);
        }
        if (!asset.empty()) {
            _view.aboutText += _view.aboutText.empty() ? "" : ", ";
            _view.aboutText += Format("{}{}", kAssetPrefix, asset);
        }

        TodoEntryQuery query;
        query.search = _view.search;
        query.mine = _view.mine;
        query.status = _view.status;
        query.area = _view.areaFilter == _view.areaItems.front() ? String() : _view.areaFilter;
        query.tag = _view.tag == _view.tagItems.front() ? String() : _view.tag;
        query.aboutHere = _view.aboutHere;
        TodoEntryFocus focus;
        focus.person = String(session.GetPersonName());
        focus.node = node;
        focus.asset = asset;
        _shown = FilterTodoEntries(entries, query, focus);

        _view.rows.resize(_shown.size());
        for (size_t i = 0; i < _shown.size(); ++i) {
            WriteRow(_view.rows[i], entries[_shown[i]], _selectedId);
        }
        _view.hasRows = !_shown.empty();
        _view.countText = Format("{} of {}", _shown.size(), entries.size());
        if (_view.hasRows) {
            _view.emptyText.clear();
        } else if (!entries.empty()) {
            _view.emptyText = "No entry matches the filters";
        } else {
            switch (session.GetState()) {
                case TodoState::NoSignIn:
                    _view.emptyText = "Sign in to read the entries";
                    break;
                case TodoState::Idle:
                case TodoState::Loading:
                    _view.emptyText = "Loading the entries";
                    break;
                case TodoState::Ready:
                    _view.emptyText = "The store holds no open entry";
                    break;
                case TodoState::Offline:
                case TodoState::Refused:
                    _view.emptyText = "No entries were read from the store";
                    break;
            }
        }
        _view.canOpenDashboard = !MakeTodoDashboardUrl(session.GetStoreAddress(), {}).empty();

        _seenSessionVersion = session.GetVersion();
        _seenState = session.GetState();
        _seenPerson = String(session.GetPersonName());
        _seenSearch = _view.search;
        _seenStatus = _view.status;
        _seenArea = _view.areaFilter;
        _seenTag = _view.tag;
        _seenMine = _view.mine;
        _seenAbout = _view.aboutHere;
        _seenWatchVersion = _watch.GetVersion();
    }

    void TodoEntriesModel::RebuildCard() {
        const TodoSession& session = TodoSession::GetInstance();
        const TodoEntry* entry = FindSelected();
        _historyDirty = true;
        if (entry == nullptr) {
            // Only a list the store has just given says an entry is gone
            if (!_selectedId.empty() && session.GetState() == TodoState::Ready) {
                _view.goneText = Format("{} is no longer in the list", _selectedId);
                _view.hasGone = true;
                _selectedId.clear();
            }
            _view.hasCard = false;
            _view.cardId.clear();
            _view.cardTitle.clear();
            _view.cardFacts.clear();
            _view.cardTags.clear();
            _view.cardNote.clear();
            _view.cardBody.clear();
            _view.cardContext.clear();
            _view.hasNote = false;
            _view.hasContext = false;
            _view.blockedBy.clear();
            _view.blocks.clear();
            _view.hasBlockedBy = false;
            _view.hasBlocks = false;
            return;
        }
        _view.hasCard = true;
        _view.cardId = entry->id;
        _view.cardTitle = entry->title;
        _view.cardFacts = FormatTodoEntryFacts(*entry);
        _view.cardTags = Join(entry->tags);
        _view.cardNote = entry->statusNote;
        _view.hasNote = !entry->statusNote.empty();
        _view.cardBody = entry->body;
        _view.cardContext = entry->context;
        _view.hasContext = !entry->context.empty();
        WriteLinks(_view.blockedBy, entry->blockedBy, session.GetEntries());
        WriteLinks(_view.blocks, entry->blocks, session.GetEntries());
        _view.hasBlockedBy = !_view.blockedBy.empty();
        _view.hasBlocks = !_view.blocks.empty();
    }

    void TodoEntriesModel::RebuildHistory() {
        const TodoSession& session = TodoSession::GetInstance();
        _historyDirty = false;
        _seenEventsState = session.GetEventsState();
        _seenEventsId = session.GetEventsId();
        _seenEventsText = session.GetEventsText();

        _view.history.clear();
        _view.historyText.clear();
        const bool mine = !_selectedId.empty() && session.GetEventsId() == _selectedId;
        if (mine && session.GetEventsState() == TodoEventsState::Ready) {
            const Vector<TodoEvent>& events = session.GetEvents();
            _view.history.resize(events.size());
            for (size_t i = 0; i < events.size(); ++i) {
                const TodoEvent& event = events[events.size() - 1 - i];
                _view.history[i].time = event.time;
                _view.history[i].actor = event.actor;
                _view.history[i].kind = event.kind;
                _view.history[i].text = event.text;
            }
        } else if (mine && session.GetEventsState() == TodoEventsState::Failed) {
            _view.historyText = Format("The history is not available: {}", session.GetEventsText());
        } else if (!_selectedId.empty() && session.GetState() != TodoState::NoSignIn) {
            _view.historyText = String(kLoadingHistory);
        }
        _view.hasHistoryText = !_view.historyText.empty();
    }

    // A failed read of the same version is not asked again (no loop of requests against a store that says no); the person's click or a new
    // version of the entry is.
    void TodoEntriesModel::AskForHistory() {
        TodoSession& session = TodoSession::GetInstance();
        const TodoEntry* entry = FindSelected();
        if (entry == nullptr) {
            return;
        }
        const bool wanted = _historyWanted || session.GetEventsId() != _selectedId || (session.GetEventsState() != TodoEventsState::Loading && session.GetEventsVersion() != entry->version);
        if (wanted && session.RequestEvents(_selectedId)) {
            _historyWanted = false;
        }
    }

    // The signal file is looked at on every frame of an open panel (it gates itself) so a change seen while the session is busy is kept
    void TodoEntriesModel::PollWhenDue() {
        if (!_open) {
            return;
        }
        const double now = Now();
        _signalPending = _signal.Check(now) || _signalPending;
        TodoSession& session = TodoSession::GetInstance();
        const TodoState state = session.GetState();
        if ((state != TodoState::Ready && state != TodoState::Offline) || session.IsBusy()) {
            return;
        }
        const double waited = now - _lastPoll;
        if (waited >= kTodoPollSeconds || (_signalPending && waited >= kTodoMinPollGapSeconds)) {
            _lastPoll = now;
            _signalPending = false;
            session.Poll();
        }
    }

    void TodoEntriesModel::Select(StringView id) {
        if (FindEntry(id) == nullptr) {
            return;
        }
        _selectedId = String(id);
        _historyWanted = true;
        _view.goneText.clear();
        _view.hasGone = false;
        _dirty = true;
    }

    void TodoEntriesModel::ClearFilters() {
        _view.search.clear();
        _view.mine = false;
        _view.aboutHere = false;
        _view.status = _view.statusItems.empty() ? String() : _view.statusItems.front();
        _view.areaFilter = _view.areaItems.empty() ? String() : _view.areaItems.front();
        _view.tag = _view.tagItems.empty() ? String() : _view.tagItems.front();
    }

    void TodoEntriesModel::OpenDashboard() {
        const TodoEntry* entry = FindSelected();
        const String url = MakeTodoDashboardUrl(TodoSession::GetInstance().GetStoreAddress(), entry != nullptr ? StringView(entry->area) : StringView());
        _view.notice = url.empty() ? String(kBadAddress) : (_opener != nullptr ? _opener : &OpenTodoUrl)(url);
    }

    void TodoEntriesModel::StartAgent() {
        if (!_view.hasCard) {
            return;
        }
        TodoStartAgentRequestEvent::Emit(_selectedId);
    }

    bool TodoEntriesModel::RunCommand(StringView id, StringView argument) {
        const auto is = [id](PoolString command) { return id == command.ToStringView(); };
        const bool known = is(EditorCommandIds::kTodoEntriesSelect) || is(EditorCommandIds::kTodoEntriesClearFilters) || is(EditorCommandIds::kTodoEntriesOpenDashboard) ||
                           is(EditorCommandIds::kTodoEntriesStartAgent);
        if (!known) {
            return false;
        }
        if (!_open) {
            return true;
        }
        _view.notice.clear();
        if (is(EditorCommandIds::kTodoEntriesSelect)) {
            Select(argument);
        } else if (is(EditorCommandIds::kTodoEntriesClearFilters)) {
            ClearFilters();
        } else if (is(EditorCommandIds::kTodoEntriesStartAgent)) {
            StartAgent();
        } else {
            OpenDashboard();
        }
        _view.hasNotice = !_view.notice.empty();
        return true;
    }

}  // namespace BECore
