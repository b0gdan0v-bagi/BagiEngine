#include "TodoPanelModel.h"

#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Logger/LogHistory.h>
#include <BECore/Utils/HexText.h>
#include <Events/RenderEvents.h>
#include <Generated/TodoPanelModel.gen.hpp>
#include <SDL3/SDL_time.h>
#include <Widgets/AssetBrowser/AssetEvents.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorPanelIds.h>
#include <Widgets/EditorLayout/EditorPanelRegistry.h>
#include <Widgets/EditorLayout/EditorSettings.h>
#include <Widgets/SceneEditor/SceneSelectionEvents.h>
#include <Widgets/Todo/TodoChangeSignal.h>
#include <Widgets/Todo/TodoContext.h>
#include <Widgets/Todo/TodoContextControl.h>
#include <Widgets/Todo/TodoEvents.h>
#include <Widgets/Todo/TodoForm.h>
#include <Widgets/Todo/TodoOpenUrl.h>
#include <Widgets/Todo/TodoText.h>
#include <Widgets/Viewport/ViewportCapture.h>

namespace BECore {

    namespace {

        constexpr StringView kListSeparator = ", ";
        constexpr StringView kStoppedHint = "stopped";
        constexpr StringView kNoContext = "Context is not attached";
        constexpr StringView kWindowTitle = "Todo";
        constexpr StringView kNewTagPrefix = "new tag: ";
        constexpr StringView kPreviewIndent = "  ";
        constexpr StringView kSigningIn = "Signing in...";
        constexpr StringView kOpenByHand = "Open the store's page in a browser and enter the code there.";
        constexpr StringView kBeingEdited = "Being edited: Send replaces it, Clear leaves it as it is";
        constexpr StringView kEditedElsewhere = "Another editor asked to send the entry you are editing: discard it in the list, or clear the form.";
        constexpr StringView kMaybeSentBefore = "the store holds an entry with this id; it may be this one, sent before: look in the Entries tab";
        constexpr StringView kNoCliLogin = "No sign-in of todo.py was found: open Advanced and type the store's address, or run `todo.py login <address>` in a terminal.";

        /// Copies @p value into @p field when it differs; true when it did
        bool SetIf(String& field, const String& value) {
            if (field == value) {
                return false;
            }
            field = value;
            return true;
        }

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

        /// The context object as one `key: value` line each; the log's lines are indented under `log:`
        String FormatPreview(StringView json) {
            JsonTape tape;
            if (!tape.Parse(json).has_value()) {
                return String(json);
            }
            const JsonView root(tape, 0);
            String text;
            String value;
            for (const JsonMember member : root.Members()) {
                const Optional<StringView> key = member.key.Text();
                if (!key) {
                    continue;
                }
                if (!text.empty()) {
                    text += '\n';
                }
                text.append(key->data(), key->size());
                text += ':';
                if (member.value.IsArray()) {
                    for (const JsonView item : member.value.Items()) {
                        if (item.ReadText(value)) {
                            text += '\n';
                            text.append(kPreviewIndent.data(), kPreviewIndent.size());
                            text += value;
                        }
                    }
                } else if (member.value.ReadText(value)) {
                    text += ' ';
                    text += value;
                }
            }
            return text;
        }

        String SignedInText(const TodoSession& session) {
            const StringView name = session.GetPersonName();
            return name.empty() ? Format("Signed in at {}", session.GetStoreAddress()) : Format("Signed in as {} at {}", name, session.GetStoreAddress());
        }

        /// What makes the id of a title with no ASCII letter or digit its own: the local date, when the system tells it, and random digits
        String MakeIdSuffix() {
            String random = RandomHex(1).substr(0, kTodoIdRandomDigits);
            SDL_Time now = 0;
            SDL_DateTime date{};
            if (!SDL_GetCurrentTime(&now) || !SDL_TimeToDateTime(now, &date, true)) {
                return random;
            }
            return Format("{:04}{:02}{:02}-{}", date.year, date.month, date.day, random);
        }

        void WriteRow(TodoPendingRow& row, const TodoOutboxItem& item, bool storeOffline, StringView address, bool edited) {
            row.id = item.entry.id;
            row.title = item.entry.title;
            row.status = String(EnumUtils<TodoOutboxState>::ToString(item.state));
            row.canEdit = item.state == TodoOutboxState::Refused;
            row.canSendNow = item.state != TodoOutboxState::Sending;
            row.canDiscard = item.state != TodoOutboxState::Sending;
            if (edited && item.state == TodoOutboxState::Refused) {
                row.canEdit = false;
                row.canSendNow = false;
                row.text = String(kBeingEdited);
                row.style = PanelTextStyle::Warning;
                return;
            }
            switch (item.state) {
                case TodoOutboxState::Waiting:
                    if (item.store.empty() || item.store != address) {
                        row.text = Format("Waiting, filed for {}: Send now sends it to the store you are signed in to", item.store.empty() ? StringView("no store") : StringView(item.store));
                        row.style = PanelTextStyle::Warning;
                        break;
                    }
                    row.text = storeOffline ? "Waiting: the store did not answer" : "Waiting to be sent";
                    row.style = storeOffline ? PanelTextStyle::Warning : PanelTextStyle::Disabled;
                    break;
                case TodoOutboxState::Sending:
                    row.text = "Sending";
                    row.style = PanelTextStyle::Normal;
                    break;
                case TodoOutboxState::Refused:
                    row.text = item.refusal;
                    row.style = PanelTextStyle::Error;
                    break;
            }
        }

    }  // namespace

    void TodoPanelModel::Initialize() {
        Subscribe<SceneNodeSelectedEvent, &TodoPanelModel::OnNodeSelected>(this);
        Subscribe<SceneSelectionChangedEvent, &TodoPanelModel::OnSelectionChanged>(this);
        Subscribe<AssetSelectedEvent, &TodoPanelModel::OnAssetSelected>(this);
        Subscribe<TodoNewEntryRequestEvent, &TodoPanelModel::OnNewEntryRequest>(this);
        Subscribe<RenderEvents::ImGuiNewFrameEvent, &TodoPanelModel::OnImGuiNewFrame>(this);
        // The model is made with its panel whether the tab is open or not, so the method answers with the tab closed
        _registeredOn = _control != nullptr ? _control : &CoreManager::GetControlService();
        RegisterTodoContextControl(*_registeredOn, _source);
        if (!_userDirectorySet) {
            _userDirectory = EditorUserDirectory();
        }
        TodoSession& session = TodoSession::GetInstance();
        session.SetUserDirectory(_userDirectory);
        // A flow of an earlier model of this tab has nobody to drive it
        session.CancelSignIn();
        ReloadSignInUnlessBusy();
        ReadOutbox();
    }

    TodoPanelModel::~TodoPanelModel() {
        if (_registeredOn != nullptr) {
            UnregisterTodoContextControl(*_registeredOn);
        }
    }

    TypedRef TodoPanelModel::GetObject() {
        return TypedRef::Of(_view);
    }

    void TodoPanelModel::SetClock(ClockFn clock) {
        _clock = clock;
    }

    void TodoPanelModel::SetUrlOpener(UrlOpener opener) {
        _opener = opener;
    }

    void TodoPanelModel::SetCliLoginPath(Path file) {
        _cliLoginPath = std::move(file);
    }

    void TodoPanelModel::SetUserDirectory(Path directory) {
        _userDirectory = std::move(directory);
        _userDirectorySet = true;
    }

    void TodoPanelModel::SetHistory(LogHistory* history) {
        _source.SetHistory(history);
    }

    void TodoPanelModel::SetControl(ControlService* control) {
        _control = control;
    }

    double TodoPanelModel::Now() const {
        return _clock != nullptr ? _clock() : TodoSteadySeconds();
    }

    // The pointers of these events are valid for the frame of the event only: the handlers keep none and the next Update asks ReadSelection
    void TodoPanelModel::OnNodeSelected(const SceneNodeSelectedEvent& /*event*/) {
        _contextStale = true;
    }

    void TodoPanelModel::OnSelectionChanged(const SceneSelectionChangedEvent& /*event*/) {
        _contextStale = true;
    }

    void TodoPanelModel::OnAssetSelected(const AssetSelectedEvent& event) {
        _source.SetAsset(String(event.path.ToStringView()));
        _contextStale = true;
    }

    // Answers with the panel closed too and never opens it: the body is seeded now, and the tab is selected when the person opens the panel
    void TodoPanelModel::OnNewEntryRequest(const TodoNewEntryRequestEvent& event) {
        IEditorPanel* const panel = EditorPanelRegistry::GetInstance().Find(EditorPanelIds::kTodo);
        if (panel == nullptr) {
            return;
        }
        _view.selectNewEntryTab = true;
        const String line = Format("From the chat \"{}\" ({}).", event.tabTitle, event.program);
        _view.body = _view.body.empty() ? line : Format("{}\n\n{}", _view.body, line);
    }

    // A closed panel gets no Update, and the send lock of its request is held until the answer is taken
    void TodoPanelModel::OnImGuiNewFrame(const RenderEvents::ImGuiNewFrameEvent& /*event*/) {
        if (_open || !_sendLock) {
            return;
        }
        TodoSession::GetInstance().Update();
        HandleSubmitResult();
    }

    // A reload drops the request in flight as Offline, though the store may have answered a submit already: the entry would go again and the
    // store, which refuses a used id, would turn it into a refusal
    void TodoPanelModel::ReloadSignInUnlessBusy() {
        TodoSession& session = TodoSession::GetInstance();
        if (!session.IsBusy()) {
            session.ReloadSignIn();
        }
    }

    void TodoPanelModel::OnOpenChanged(bool open) {
        _open = open;
        if (!open) {
            // Nothing polls while the tab is not shown; the address stays in the field
            TodoSession::GetInstance().CancelSignIn();
            // A tab that is not drawn clears nothing, so a request left true would select the tab on a later opening
            _view.selectNewEntryTab = false;
            _dirty = true;
            return;
        }
        TodoSession& session = TodoSession::GetInstance();
        ReloadSignInUnlessBusy();
        // Another editor may have filed, sent or discarded entries since
        ReadOutbox();
        _contextStale = true;
        _submitOffline = false;
        _hasTried = false;
        _sendBlockedAt.reset();
        _dirty = true;
        if (session.GetState() == TodoState::NoSignIn) {
            FillLoginAddress();
        }
        session.Refresh();
    }

    // Read at the moments the sign-in may be wanted (the panel opens, the sign-in is gone), never per frame: the CLI's file is a read
    void TodoPanelModel::FillLoginAddress() {
        if (!TrimTodoText(_view.loginAddress).empty()) {
            return;
        }
        const std::expected<Optional<TodoLogin>, String> cli = ImportTodoCliLogin(_cliLoginPath);
        _view.loginAddress = cli && *cli ? (*cli)->url : _lastStoreAddress;
    }

    void TodoPanelModel::Update() {
        TodoSession::GetInstance().Update();
        HandleSubmitResult();
        SendNextWaiting();
        OpenSignInPage();

        const bool formMoved = TakeFormChanges();
        TodoSession& session = TodoSession::GetInstance();
        const bool addressMoved = SetIf(_seenLoginAddress, _view.loginAddress);
        const bool listsMoved = _dirty || !_listsBuilt || session.GetVersion() != _seenSessionVersion || session.GetState() != _seenState || _outbox.GetVersion() != _seenOutboxVersion ||
                                session.GetStatusText() != _seenStatusText || session.GetSignIn().GetVersion() != _seenSignInVersion || session.IsSignInRejected() != _seenRejected;
        if (listsMoved) {
            RebuildLists();
        } else if (addressMoved) {
            RebuildSignIn();
        }
        if (listsMoved || formMoved) {
            RebuildTagHint();
        }
        if (ContextKeyMoved()) {
            RebuildPreview();
        }
        // A condition of the asset reads a bool, not whether a text is empty; the commands set formError in many places, so the flags follow it here
        _view.hasFormError = !_view.formError.empty();
        _view.hasTagHint = !_view.tagHint.empty();
    }

    bool TodoPanelModel::TakeFormChanges() {
        bool changed = SetIf(_seenTitle, _view.title);
        changed = SetIf(_seenBody, _view.body) || changed;
        changed = SetIf(_seenTags, _view.tagsText) || changed;
        if (_view.attachContext != _seenAttach) {
            _seenAttach = _view.attachContext;
            changed = true;
        }
        if (_view.area != _modelArea) {
            _modelArea = _view.area;
            _areaChosen = true;
            changed = true;
        }
        if (changed && !_view.formError.empty()) {
            _view.formError.clear();
        }
        return changed;
    }

    void TodoPanelModel::RebuildLists() {
        const TodoSession& session = TodoSession::GetInstance();
        _seenSessionVersion = session.GetVersion();
        _seenOutboxVersion = _outbox.GetVersion();
        const TodoState previousState = _seenState;
        _seenState = session.GetState();
        _seenStatusText = session.GetStatusText();
        _seenRejected = session.IsSignInRejected();
        _dirty = false;
        _listsBuilt = true;

        if (_seenState != TodoState::NoSignIn) {
            if (const StringView address = session.GetStoreAddress(); !address.empty() && StringView(_lastStoreAddress) != address) {
                _lastStoreAddress.assign(address.data(), address.size());
            }
        } else if (previousState != TodoState::NoSignIn) {
            FillLoginAddress();
        }

        // The areas the store last named outlive a reload of the sign-in, so the form works offline; with none ever read the person may still
        // file an entry for the active game or the engine, and the store has the last word
        if (_seenState == TodoState::NoSignIn) {
            _knownAreas.clear();
        } else if (!session.GetAreas().empty()) {
            _knownAreas = session.GetAreas();
        } else if (_knownAreas.empty() && _seenState != TodoState::NoSignIn) {
            TodoArea guess;
            guess.id = CurrentTodoGame().Empty() ? String(kTodoEngineArea) : String(CurrentTodoGame().ToStringView());
            _knownAreas.push_back(std::move(guess));
        }
        const Vector<TodoArea>& areas = _knownAreas;
        _view.areaItems.clear();
        _view.areaHints.clear();
        for (const bool stopped : {false, true}) {
            for (const TodoArea& area : areas) {
                if (area.stopped == stopped) {
                    _view.areaItems.push_back(area.id);
                    _view.areaHints.push_back(stopped ? String(kStoppedHint) : String());
                }
            }
        }
        _view.hasAreas = !_view.areaItems.empty();
        // The default is chosen once the areas are known and until the person chooses; a choice the store no longer has is dropped
        if (_view.hasAreas && (!_areaChosen || !ContainsTodoString(_view.areaItems, _view.area))) {
            _view.area = ChooseDefaultArea(areas, CurrentTodoGame().ToStringView());
            _modelArea = _view.area;
            _areaChosen = false;
        }

        const bool storeOffline = _seenState == TodoState::Offline || _submitOffline;
        _view.pending.resize(_outbox.Items().size());
        for (size_t i = 0; i < _view.pending.size(); ++i) {
            const TodoOutboxItem& item = _outbox.Items()[i];
            WriteRow(_view.pending[i], item, storeOffline, session.GetStoreAddress(), item.entry.id == _editingId);
        }
        _view.showPending = !_view.pending.empty();
        _view.windowTitle = _view.pending.empty() ? String(kWindowTitle) : Format("{} ({})", kWindowTitle, _view.pending.size());

        _view.showSignIn = _seenState == TodoState::NoSignIn || _seenRejected;
        _view.canSend = _view.hasAreas && _outboxUsable;
        _view.notice = _notice;
        _view.hasNotice = !_notice.empty();

        const String& status = _seenStatusText;
        switch (_seenState) {
            case TodoState::NoSignIn:
                if (session.GetSignIn().IsRunning()) {
                    _view.stateText = String(kSigningIn);
                } else {
                    _view.stateText = status.empty() ? String("Not signed in") : status;
                }
                _view.stateStyle = PanelTextStyle::Warning;
                break;
            case TodoState::Idle:
                _view.stateText = "Not loaded yet";
                _view.stateStyle = PanelTextStyle::Disabled;
                break;
            case TodoState::Loading:
                _view.stateText = "Loading from the store";
                _view.stateStyle = PanelTextStyle::Disabled;
                break;
            case TodoState::Ready:
                if (_submitOffline) {
                    _view.stateText = "The store did not take the last entry; it will be tried again";
                    _view.stateStyle = PanelTextStyle::Warning;
                } else {
                    _view.stateText = SignedInText(session);
                    _view.stateStyle = PanelTextStyle::Success;
                }
                break;
            case TodoState::Offline:
                _view.stateText = Format("The store does not answer: {}", status);
                _view.stateStyle = PanelTextStyle::Warning;
                break;
            case TodoState::Refused:
                _view.stateText = _seenRejected ? Format("The store does not accept the sign-in: {}", status) : Format("The store said no: {}", status);
                _view.stateStyle = PanelTextStyle::Error;
                break;
        }
        RebuildSignIn();
    }

    void TodoPanelModel::RebuildSignIn() {
        const TodoSession& session = TodoSession::GetInstance();
        const TodoSignInFlow& flow = session.GetSignIn();
        _seenSignInVersion = flow.GetVersion();
        const bool running = flow.IsRunning();
        if (!running) {
            _pageNote.clear();
        }
        _view.signInRunning = running;
        _view.signInCode = flow.GetCode();
        _view.signInPage = flow.GetPage();
        _view.hasSignInPage = !_view.signInPage.empty();
        // Only a run and a failure speak: a finished flow's line is the state line's "Signed in as", a cancelled one needs no sentence
        const bool speaks = running || flow.GetPhase() == TodoSignInPhase::Failed;
        _view.signInText = speaks ? flow.GetText() : String();
        if (running && !_pageNote.empty()) {
            _view.signInText += ' ';
            _view.signInText += _pageNote;
        }
        _view.hasSignInText = !_view.signInText.empty();
        // The asset draws a line per style, so no text is the style no line is drawn for
        _view.signInStyle = !_view.hasSignInText ? PanelTextStyle::Disabled : (running ? PanelTextStyle::Normal : PanelTextStyle::Error);
        _view.canSignIn = !session.IsBusy() && (session.GetState() == TodoState::NoSignIn || session.IsSignInRejected());
    }

    // The flow decides that the page is the store's own; the model only hands it to the browser, once, and a failure is no stop: the code is on screen
    void TodoPanelModel::OpenSignInPage() {
        TodoSession& session = TodoSession::GetInstance();
        if (!session.GetSignIn().ShouldOpenPage()) {
            return;
        }
        const String page = session.GetSignIn().GetPage();
        session.OnSignInPageOpened();
        const String failure = (_opener != nullptr ? _opener : &OpenTodoUrl)(page);
        if (!failure.empty()) {
            _pageNote = Format("{} {}", failure, kOpenByHand);
        }
        _dirty = true;
    }

    // The CLI's login is the quiet way in; a typed address other than its store is a person's choice of another store, and wins
    void TodoPanelModel::SignIn() {
        _pageNote.clear();
        _dirty = true;
        TodoSession& session = TodoSession::GetInstance();
        const bool rejected = session.IsSignInRejected();
        const bool typed = !TrimTodoText(_view.loginAddress).empty();
        // A rejected sign-in still knows its store, so the browser flow goes there with no address typed
        const String address = rejected && !typed ? String(session.GetStoreAddress()) : _view.loginAddress;
        if ((rejected || session.GetState() == TodoState::NoSignIn) && !session.IsBusy()) {
            const std::expected<Optional<TodoLogin>, String> cli = ImportTodoCliLogin(_cliLoginPath);
            if (cli && *cli && !session.IsRejectedToken((*cli)->token)) {
                const std::expected<String, String> checked = typed ? CheckTodoAddress(_view.loginAddress) : std::expected<String, String>(String());
                if (checked && (!typed || *checked == (*cli)->url)) {
                    UseCliLogin(**cli);
                    return;
                }
            }
            if (!typed && !rejected) {
                _notice = cli ? String(kNoCliLogin) : cli.error();
                return;
            }
        }
        if (std::expected<void, String> started = session.StartSignIn(address); !started) {
            _notice = std::move(started.error());
        } else {
            _notice.clear();
        }
    }

    void TodoPanelModel::RebuildTagHint() {
        const TodoTagSplit split = ClassifyTodoTags(SplitTodoTagText(_view.tagsText), TodoSession::GetInstance().GetTags());
        _view.tagHint = split.newTags.empty() ? String() : Format("{}{}", kNewTagPrefix, Join(split.newTags));
    }

    bool TodoPanelModel::ContextKeyMoved() {
        if (!_previewBuilt || _view.attachContext != _previewAttach || KeepsContext() != _previewKept) {
            return true;
        }
        if (!_view.attachContext || _previewKept) {
            return false;
        }
        if (_contextStale || GetLastViewportCapture().serial != _seenCaptureSerial || CurrentTodoGame() != _seenGame || CurrentTodoScene() != _seenScene) {
            return true;
        }
        if (_source.GetHistory() != _seenHistory) {
            return true;
        }
        NoteNewLogRecords();
        return _logPending && _view.newEntryShown && Now() - _previewAt >= kTodoLogPreviewSeconds;
    }

    void TodoPanelModel::NoteNewLogRecords() {
        const LogHistory* history = _source.GetHistory();
        if (history == nullptr || history->GetVersion() == _seenHistoryVersion) {
            return;
        }
        _seenHistoryVersion = history->GetVersion();
        // Newest first, down to the records looked at before; Debug ones are not part of the context
        for (size_t i = history->Size(); !_logPending && i > 0 && history->At(i - 1).sequence >= _seenLogSequence; --i) {
            _logPending = history->At(i - 1).level != LogLevel::Debug;
        }
        _seenLogSequence = history->GetNextSequence();
    }

    String TodoPanelModel::MakeContext() {
        _seenCaptureSerial = GetLastViewportCapture().serial;
        _seenGame = CurrentTodoGame();
        _seenScene = CurrentTodoScene();
        return _source.GatherJson();
    }

    void TodoPanelModel::RebuildPreview() {
        _previewBuilt = true;
        _previewAttach = _view.attachContext;
        _previewKept = KeepsContext();
        if (!_view.attachContext) {
            _view.contextPreview = String(kNoContext);
            return;
        }
        if (_previewKept) {
            _view.contextPreview = FormatPreview(_editingContext);
            return;
        }
        const LogHistory* history = _source.GetHistory();
        _seenHistory = history;
        _seenHistoryVersion = history != nullptr ? history->GetVersion() : 0;
        _seenLogSequence = history != nullptr ? history->GetNextSequence() : 0;
        _logPending = false;
        _previewAt = Now();
        _view.contextPreview = FormatPreview(MakeContext());
        _contextStale = false;
    }

    bool TodoPanelModel::IsTaken(StringView id) const {
        for (const TodoEntry& entry : TodoSession::GetInstance().GetEntries()) {
            if (entry.id == id) {
                return true;
            }
        }
        return _outbox.Find(id) != nullptr || ContainsTodoString(_retiredIds, id);
    }

    bool TodoPanelModel::FormIsEmpty() const {
        return _view.title.empty() && _view.body.empty() && _view.tagsText.empty();
    }

    bool TodoPanelModel::ReadOutbox() {
        std::expected<TodoOutboxLoad, String> loaded = ReadTodoOutbox(_userDirectory);
        _dirty = true;
        if (!loaded) {
            _notice = std::move(loaded.error());
            _outboxUsable = false;
            return false;
        }
        // The sentence of a file that could not be used is stale once it can; any other one stays until there is a new one
        if (!_outboxUsable || !loaded->notice.empty()) {
            _notice = std::move(loaded->notice);
        }
        _outboxUsable = true;
        DropUnwrittenRemovals(loaded->outbox);
        TakeOutbox(std::move(loaded->outbox));
        return true;
    }

    void TodoPanelModel::TakeOutbox(TodoOutbox outbox) {
        _outbox = std::move(outbox);
        // The file does not know what is on its way
        if (!_sendingId.empty()) {
            _outbox.MarkSending(_sendingId);
        }
        // Another object counts its own versions, so the version tells nothing here
        _dirty = true;
    }

    std::expected<void, String> TodoPanelModel::ChangeOutbox(TodoOutboxChange change) {
        std::expected<TodoOutboxLoad, String> changed = ChangeTodoOutbox(_userDirectory, [this, &change](TodoOutbox& outbox) {
            DropUnwrittenRemovals(outbox);
            return change(outbox);
        });
        if (!changed) {
            return std::unexpected(std::move(changed.error()));
        }
        _unwrittenRemovals.clear();
        _outboxUsable = true;
        _notice = std::move(changed->notice);
        TakeOutbox(std::move(changed->outbox));
        return {};
    }

    void TodoPanelModel::ChangeOutboxOrKeep(FunctionRef<void(TodoOutbox&)> change, StringView removedId) {
        // Copied first: the id may be a view into the list the change replaces
        const String removed(removedId);
        std::expected<void, String> changed = ChangeOutbox([&change](TodoOutbox& outbox) -> std::expected<void, String> {
            change(outbox);
            return {};
        });
        if (changed) {
            return;
        }
        change(_outbox);
        if (!removed.empty()) {
            _unwrittenRemovals.push_back(removed);
        }
        _notice = std::move(changed.error());
        _dirty = true;
    }

    void TodoPanelModel::DropUnwrittenRemovals(TodoOutbox& outbox) const {
        for (const String& id : _unwrittenRemovals) {
            outbox.OnDone(id);
        }
    }

    bool TodoPanelModel::SendItem(StringView id) {
        const TodoOutboxItem* item = _outbox.Find(id);
        TodoSession& session = TodoSession::GetInstance();
        if (item == nullptr || item->state != TodoOutboxState::Waiting || _sendLock || session.IsBusy()) {
            return false;
        }
        // Copied first: the id may be a view into the list the read below replaces
        const String target(id);
        std::expected<EditorFileLock, String> lock = EditorFileLock::Acquire(_userDirectory / kTodoSendLockFile, 0);
        // Another editor may have sent or discarded it since the list was made
        if (!lock || !ReadOutbox()) {
            _sendBlockedAt = Now();
            return false;
        }
        item = _outbox.Find(target);
        const StringView address = session.GetStoreAddress();
        if (item == nullptr || item->state != TodoOutboxState::Waiting || address.empty() || item->store != address) {
            return false;
        }
        const bool wasSent = item->sent;
        // On disk before the request: an editor that ends with it on its way still knows that the store may hold the entry
        String notice = _notice;
        std::expected<void, String> marked = ChangeOutbox([&target](TodoOutbox& outbox) -> std::expected<void, String> {
            outbox.MarkSent(target, true);
            return {};
        });
        if (!marked) {
            _notice = std::move(marked.error());
            _sendBlockedAt = Now();
            _dirty = true;
            return false;
        }
        if (_notice.empty()) {
            _notice = std::move(notice);
        }
        item = _outbox.Find(target);
        if (item == nullptr || item->state != TodoOutboxState::Waiting || !session.SubmitNewEntry(item->entry)) {
            return false;
        }
        _sendingWasSent = wasSent;
        _sendLock = std::move(*lock);
        _sendingId = target;
        _outbox.MarkSending(target);
        _hasTried = true;
        _lastTry = Now();
        _dirty = true;
        return true;
    }

    void TodoPanelModel::SendNextWaiting() {
        const TodoSession& session = TodoSession::GetInstance();
        if (!_open || session.IsBusy() || session.GetState() == TodoState::NoSignIn || session.IsSignInRejected()) {
            return;
        }
        const TodoOutboxItem* next = _outbox.NextToSend(session.GetStoreAddress());
        if (next == nullptr || (_sendBlockedAt && Now() - *_sendBlockedAt < kTodoSendLockRetrySeconds)) {
            return;
        }
        const bool storeOffline = session.GetState() == TodoState::Offline || _submitOffline;
        if (storeOffline && _hasTried && Now() - _lastTry < kTodoRetrySeconds) {
            return;
        }
        SendItem(String(next->entry.id));
    }

    void TodoPanelModel::HandleSubmitResult() {
        Optional<TodoSubmitResult> result = TodoSession::GetInstance().TakeSubmitResult();
        if (!result) {
            return;
        }
        // Another model of an earlier open of the tab may have sent it: the result names the entry, and whether it was tried before is not
        // known here, so it counts as tried
        const bool earlierTry = _sendingId.empty() || _sendingWasSent;
        const String sent = _sendingId.empty() ? result->id : std::move(_sendingId);
        _sendingId.clear();
        _dirty = true;
        const bool forgetSent = !result->mayBeStored && !earlierTry;
        switch (result->kind) {
            case TodoSubmitKind::Done:
                _submitOffline = false;
                ChangeOutboxOrKeep([&sent](TodoOutbox& outbox) { outbox.OnDone(sent); }, sent);
                // The store has the entry now; its id is taken for the next one. A closed panel asks nothing: opening it does
                if (_open) {
                    TodoSession::GetInstance().Refresh();
                }
                break;
            case TodoSubmitKind::Offline:
            case TodoSubmitKind::SignInRejected:
                // A rejected sign-in is no fault of the entry and no offline store: it waits for the next sign-in
                _submitOffline = result->kind == TodoSubmitKind::Offline;
                if (_submitOffline) {
                    _lastTry = Now();
                }
                _outbox.OnOffline(sent);
                if (forgetSent) {
                    ChangeOutboxOrKeep([&sent](TodoOutbox& outbox) { outbox.MarkSent(sent, false); }, {});
                }
                break;
            case TodoSubmitKind::Refused:
                _submitOffline = false;
                Refuse(sent, result->text, forgetSent);
                break;
            case TodoSubmitKind::IdTaken: {
                _submitOffline = false;
                const auto found = _idRenames.find(sent);
                const uint32_t renames = found != _idRenames.end() ? found->second : 0;
                if (earlierTry) {
                    Refuse(sent, String(kMaybeSentBefore), false);
                } else if (renames < kTodoMaxIdRenames) {
                    RenameTakenEntry(sent, renames + 1);
                } else {
                    Refuse(sent, result->text, true);
                }
                break;
            }
        }
        // Only now: another editor that takes the lock reads what became of the entry
        _sendLock.reset();
    }

    void TodoPanelModel::Refuse(const String& id, const String& refusal, bool forgetSent) {
        ChangeOutboxOrKeep(
            [&id, &refusal, forgetSent](TodoOutbox& outbox) {
                // The file's row is waiting, and only one that is being sent takes a refusal
                outbox.MarkSending(id);
                outbox.OnRefused(id, refusal);
                if (forgetSent) {
                    outbox.MarkSent(id, false);
                }
            },
            {});
    }

    void TodoPanelModel::RenameTakenEntry(const String& id, uint32_t renames) {
        // The store holds it, though the list may not show it: a closed entry, or one this token cannot read
        _retiredIds.push_back(id);
        const String suffix = MakeIdSuffix();
        String renamed;
        ChangeOutboxOrKeep(
            [this, &id, &suffix, &renamed](TodoOutbox& outbox) {
                const TodoOutboxItem* item = outbox.Find(id);
                if (item == nullptr) {
                    return;
                }
                if (renamed.empty()) {
                    renamed = MakeTodoEntryId(item->entry.title, suffix, [this, &outbox](StringView candidate) { return outbox.Find(candidate) != nullptr || IsTaken(candidate); });
                }
                outbox.Rename(id, renamed);
            },
            {});
        if (!renamed.empty()) {
            _idRenames[renamed] = renames;
        }
    }

    void TodoPanelModel::Send() {
        if (!_outboxUsable) {
            _view.formError = "The file of waiting entries cannot be used; see the notice above.";
            return;
        }
        TodoNewEntry entry;
        entry.title = String(TrimTodoText(_view.title));
        entry.body = _view.body;
        entry.area = _view.area;
        if (String problem = CheckTodoNewEntry(entry); !problem.empty()) {
            _view.formError = std::move(problem);
            return;
        }
        const TodoSession& session = TodoSession::GetInstance();
        TodoTagSplit tags = ClassifyTodoTags(SplitTodoTagText(_view.tagsText), session.GetTags());
        entry.tags = std::move(tags.tags);
        entry.newTags = std::move(tags.newTags);
        entry.inbox = true;
        if (_view.attachContext) {
            entry.context = KeepsContext() ? _editingContext : MakeContext();
        }
        // The id, the limit and the size are checked against the file as it is now: another editor may have queued since
        const String suffix = MakeIdSuffix();
        const String store(session.GetStoreAddress());
        std::expected<void, String> added = ChangeOutbox([this, &entry, &suffix, &store](TodoOutbox& outbox) -> std::expected<void, String> {
            // The edited entry goes out in the same write: one that is waiting again may be on its way from another editor
            if (!_editingId.empty() && outbox.Find(_editingId) != nullptr && !outbox.TakeForEdit(_editingId)) {
                return std::unexpected(String(kEditedElsewhere));
            }
            entry.id = MakeTodoEntryId(entry.title, suffix, [this, &outbox](StringView id) { return outbox.Find(id) != nullptr || IsTaken(id); });
            return outbox.Add(entry, store);
        });
        if (!added) {
            // What is not on disk is not queued: the form keeps the text
            _view.formError = std::move(added.error());
            // The sentence may be about entries another editor queued
            ReadOutbox();
            return;
        }
        _view.title.clear();
        _view.body.clear();
        _view.tagsText.clear();
        _view.formError.clear();
        EndEdit();
        _dirty = true;
    }

    void TodoPanelModel::SendNow(StringView id) {
        const TodoOutboxItem* item = _outbox.Find(id);
        if (item == nullptr || item->state == TodoOutboxState::Sending || id == _editingId) {
            return;
        }
        const TodoSession& session = TodoSession::GetInstance();
        // The person's word that it goes to this store, whatever it was filed for
        const String target(id);
        const String address(session.GetStoreAddress());
        if (item->state == TodoOutboxState::Refused || (!address.empty() && item->store != address)) {
            ChangeOutboxOrKeep(
                [&target, &address](TodoOutbox& outbox) {
                    outbox.Retry(target);
                    if (!address.empty()) {
                        outbox.SetStore(target, address);
                    }
                },
                {});
        }
        _dirty = true;
        _sendBlockedAt.reset();
        if (session.GetState() == TodoState::NoSignIn || session.IsBusy() || !SendItem(id)) {
            // A later frame sends it; the delay after an offline try is for the loop, not for the person
            _hasTried = false;
        }
    }

    void TodoPanelModel::Edit(StringView id) {
        if (!FormIsEmpty()) {
            _view.formError = "Clear the form or send it before editing a waiting entry.";
            return;
        }
        // Copied first: the id may be a view into the list the read below replaces
        const String target(id);
        // The file as it is now: another editor may have discarded it or asked to send it again, and then there is nothing to edit
        if (!ReadOutbox()) {
            return;
        }
        const TodoOutboxItem* item = _outbox.Find(target);
        if (item == nullptr || item->state != TodoOutboxState::Refused) {
            return;
        }
        const TodoNewEntry& entry = item->entry;
        // The store may hold this id, so the edited entry gets another
        _retiredIds.push_back(entry.id);
        _editingId = entry.id;
        _editingContext = entry.context;
        _view.title = entry.title;
        _view.body = entry.body;
        Vector<String> tags = entry.tags;
        for (const String& tag : entry.newTags) {
            tags.push_back(tag);
        }
        _view.tagsText = Join(tags);
        _view.area = entry.area;
        _modelArea = _view.area;
        _areaChosen = true;
        _view.attachContext = !entry.context.empty();
        _view.keepContext = true;
        _view.canKeepContext = !entry.context.empty();
        _view.formError.clear();
        _previewBuilt = false;
        _dirty = true;
    }

    void TodoPanelModel::EndEdit() {
        _editingId.clear();
        _editingContext.clear();
        _view.canKeepContext = false;
        _dirty = true;
    }

    bool TodoPanelModel::KeepsContext() const {
        return !_editingContext.empty() && _view.keepContext;
    }

    void TodoPanelModel::Discard(StringView id) {
        const TodoOutboxItem* item = _outbox.Find(id);
        // The file does not know what is being sent, so the guard is on the list
        if (item == nullptr || item->state == TodoOutboxState::Sending) {
            return;
        }
        // Before the change replaces the list the id may be a view into
        if (id == _editingId) {
            EndEdit();
        }
        ChangeOutboxOrKeep([id](TodoOutbox& outbox) { outbox.Discard(id); }, id);
    }

    void TodoPanelModel::UseCliLogin(const TodoLogin& login) {
        if (std::expected<void, String> written = WriteTodoLogin(_userDirectory, login); !written) {
            _notice = std::move(written.error());
            _dirty = true;
            return;
        }
        _notice.clear();
        _dirty = true;
        TodoSession& session = TodoSession::GetInstance();
        session.ReloadSignIn();
        session.Refresh();
    }

    void TodoPanelModel::ClearForm() {
        _view.title.clear();
        _view.body.clear();
        _view.tagsText.clear();
        _view.formError.clear();
        EndEdit();
    }

    bool TodoPanelModel::RunCommand(StringView id, StringView argument) {
        const auto is = [id](PoolString command) { return id == command.ToStringView(); };
        const bool known = is(EditorCommandIds::kTodoSend) || is(EditorCommandIds::kTodoSendNow) || is(EditorCommandIds::kTodoEdit) || is(EditorCommandIds::kTodoDiscard) ||
                           is(EditorCommandIds::kTodoRefresh) || is(EditorCommandIds::kTodoClearForm) || is(EditorCommandIds::kTodoSignIn) || is(EditorCommandIds::kTodoSignInCancel);
        if (!known) {
            return false;
        }
        if (!_open) {
            return true;
        }
        if (is(EditorCommandIds::kTodoSend)) {
            Send();
        } else if (is(EditorCommandIds::kTodoSendNow)) {
            SendNow(argument);
        } else if (is(EditorCommandIds::kTodoEdit)) {
            Edit(argument);
        } else if (is(EditorCommandIds::kTodoDiscard)) {
            Discard(argument);
        } else if (is(EditorCommandIds::kTodoSignIn)) {
            SignIn();
        } else if (is(EditorCommandIds::kTodoSignInCancel)) {
            TodoSession::GetInstance().CancelSignIn();
        } else if (is(EditorCommandIds::kTodoRefresh)) {
            _hasTried = false;
            _sendBlockedAt.reset();
            _submitOffline = false;
            _dirty = true;
            TodoSession::GetInstance().Refresh();
        } else {
            ClearForm();
        }
        return true;
    }

}  // namespace BECore
