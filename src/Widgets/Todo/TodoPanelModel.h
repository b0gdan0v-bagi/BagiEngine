#pragma once

#include <BECore/File/Path.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <BECore/Widgets/PanelAssets/PanelElements.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/EditorLayout/EditorFileLock.h>
#include <Widgets/PanelAssets/IPanelModel.h>
#include <Widgets/Todo/TodoContextSource.h>
#include <Widgets/Todo/TodoOutbox.h>
#include <Widgets/Todo/TodoSession.h>
#include <cstdint>
#include <expected>

namespace BECore {

    class ControlService;
    class LogHistory;
    struct SceneNodeSelectedEvent;
    struct SceneSelectionChangedEvent;
    struct AssetSelectedEvent;
    struct TodoNewEntryRequestEvent;
    namespace RenderEvents {
        struct ImGuiNewFrameEvent;
    }

    /// The seconds between two tries to send while the store does not answer
    inline constexpr double kTodoRetrySeconds = 30.0;

    /// The seconds before the next try to send after another editor was sending, so a frame does not open the files every time
    inline constexpr double kTodoSendLockRetrySeconds = 2.0;

    /// The least seconds between two rebuilds of the context preview that the log alone asks for, since a rebuild reads files
    inline constexpr double kTodoLogPreviewSeconds = 1.0;

    /// How often an editor gives one entry whose id the store holds another id before the person has to decide
    inline constexpr uint32_t kTodoMaxIdRenames = 3;

    /// The random digits of the id of a title with no ASCII letter or digit, after the date
    inline constexpr size_t kTodoIdRandomDigits = 4;

    /// A row of the list of entries the store has not taken yet
    struct TodoPendingRow {
        BE_CLASS(TodoPendingRow)

        BE_REFLECT_FIELD String id;
        BE_REFLECT_FIELD String title;
        /// `Waiting`, `Sending` or `Refused`
        BE_REFLECT_FIELD String status;
        BE_REFLECT_FIELD String text;
        BE_REFLECT_FIELD PanelTextStyle style = PanelTextStyle::Normal;
        /// Only a refused entry goes back to the form
        BE_REFLECT_FIELD bool canEdit = false;
        /// A waiting or a refused entry is tried at once
        BE_REFLECT_FIELD bool canSendNow = false;
        /// An entry whose request is on its way is not discarded
        BE_REFLECT_FIELD bool canDiscard = false;
    };

    /**
     * @brief What `TodoPanel.xml` binds to: the new-entry form and what the model says about it
     *
     * `title`, `body`, `tagsText`, `area`, `attachContext`, `keepContext` and `newEntryShown` are written by the controls and read again by the model in its next `Update`; everything
     * else is written by the model, and only when what it shows moved.
     */
    struct TodoPanelView {
        BE_CLASS(TodoPanelView)

        BE_REFLECT_FIELD String title;
        BE_REFLECT_FIELD String body;
        /// A comma list; a name the store does not know becomes a new tag
        BE_REFLECT_FIELD String tagsText;
        /// The id of an area; the model sets the default until the person chooses one
        BE_REFLECT_FIELD String area;
        BE_REFLECT_FIELD bool attachContext = true;
        /// Send the context of the first filing again, not a fresh one; read while an entry that had one is edited
        BE_REFLECT_FIELD bool keepContext = true;
        BE_REFLECT_FIELD bool canKeepContext = false;
        /// A request to select the New entry tab: set by the model, cleared by the tab (`PanelTab::selectRequestBind`) in the frame it selects
        BE_REFLECT_FIELD bool selectNewEntryTab = false;
        /// Written by the New entry tab (`PanelTab::selectedBind`): the log rebuilds the preview only while it is shown
        BE_REFLECT_FIELD bool newEntryShown = true;

        /// The ids of the areas, those that are stopped last; `areaHints[i]` is `stopped` for them, else empty
        BE_REFLECT_FIELD Vector<String> areaItems;
        BE_REFLECT_FIELD Vector<String> areaHints;
        /// `new tag: a, b` for the typed names the store does not have; empty otherwise
        BE_REFLECT_FIELD String tagHint;
        BE_REFLECT_FIELD bool hasTagHint = false;
        /// The context as the person will send it, one `key: value` line each
        BE_REFLECT_FIELD String contextPreview;
        /// Why the last Send was refused, until a field changes
        BE_REFLECT_FIELD String formError;
        BE_REFLECT_FIELD bool hasFormError = false;
        BE_REFLECT_FIELD String stateText;
        BE_REFLECT_FIELD PanelTextStyle stateStyle = PanelTextStyle::Disabled;
        /// A problem with the files of the tab (the outbox, the sign-in), until it is dealt with
        BE_REFLECT_FIELD String notice;
        BE_REFLECT_FIELD bool hasNotice = false;
        BE_REFLECT_FIELD String windowTitle = "Todo";
        BE_REFLECT_FIELD bool showSignIn = false;
        /// The store's address the person types to sign in; written by the control, read again by the model when the command runs
        BE_REFLECT_FIELD String loginAddress;
        BE_REFLECT_FIELD bool signInRunning = false;
        /// What the person compares with the page: the code of the flow, empty unless one runs
        BE_REFLECT_FIELD String signInCode;
        /// The page's address, only when the flow trusts it enough to show (`ClassifyTodoLoginPage`)
        BE_REFLECT_FIELD String signInPage;
        BE_REFLECT_FIELD bool hasSignInPage = false;
        /// The flow's sentence while it runs or after it failed; never the secret or the token
        BE_REFLECT_FIELD String signInText;
        BE_REFLECT_FIELD bool hasSignInText = false;
        /// `Normal` while it runs, `Error` after a failure, `Disabled` with no text (the asset draws a line for `Normal` and one for `Error`)
        BE_REFLECT_FIELD PanelTextStyle signInStyle = PanelTextStyle::Disabled;
        /// Signed out or rejected, and nothing runs
        BE_REFLECT_FIELD bool canSignIn = false;
        BE_REFLECT_FIELD bool canSend = false;
        BE_REFLECT_FIELD bool showPending = false;
        BE_REFLECT_FIELD bool hasAreas = false;
        BE_REFLECT_FIELD Vector<TodoPendingRow> pending;
    };

    /**
     * @brief The model of the Todo panel asset: the new-entry form over `TodoSession` and `TodoOutbox`, with no ImGui
     *
     * Every entry the person files goes to the outbox first (written to `todo-outbox.json` before a request is made) and leaves it when the store
     * has taken it, so a closed editor, an offline store or a refusal loses nothing. Running editors share that file: every change is made by the
     * entry's id on the file as it is then (`ChangeTodoOutbox`), and the list is replaced by the result, so no editor drops or brings back what
     * another did. The file is read at Initialize, when the panel opens, with each change and before a send, never per frame.
     *
     * One editor sends at a time. kTodoSendLockFile is taken with one try before a request and held until the answer is in the outbox file; under
     * it the file is read again and only an entry still waiting there is posted. An editor that finds it taken tries again after
     * kTodoSendLockRetrySeconds (a person's "send now" or a refresh does not wait). A closed panel sends nothing, but takes the answer of its own
     * request on `ImGuiNewFrameEvent`, so the lock is not held until it is opened again. An editor that ends lets the lock go with its request
     * perhaps arrived: the store refuses the used id at the next send.
     *
     * The model sends the oldest waiting entry filed for the signed-in store in `Update` (so only while the panel is open) when the store has not
     * rejected the sign-in and the session is idle; an entry of another store, or of none, waits for a person's "send now". Before a request the
     * entry is marked `sent` in the file, so a `409` can be told apart: with no earlier try the entry takes the next id by itself, else it is
     * refused, since the store may hold this very entry. After a try that found the store offline the next one waits kTodoRetrySeconds (a
     * person's "send now" or a refresh does not).
     *
     * `todo.edit` copies a refused entry into the form and leaves it in the list and the file; `todo.send` replaces it by the edited one, under a
     * new id, in one change of the file, so a closed editor or a failure keeps the old one. `todo.clearForm` and discarding that row end the edit.
     *
     * The view is rebuilt only when a key moved: the session's and the outbox's versions and the session's state, a form field, an event of the
     * selection, the Asset Browser, the scene or the game, or the last viewport capture. A new log record that is not Debug rebuilds the preview only
     * while the New entry tab is shown, at most once in kTodoLogPreviewSeconds; Send gathers afresh whatever the preview shows. A settled frame
     * allocates nothing and never calls `ReadSelection()`, which copies.
     *
     * Commands (`EditorCommandIds`, run only while the panel is open): `todo.send`, `todo.sendNow`, `todo.edit` and `todo.discard` (the last three
     * take an entry's id), `todo.refresh`, `todo.clearForm`, `todo.signIn` and `todo.signInCancel`.
     *
     * A `TodoNewEntryRequestEvent` (a chat window's File button) is answered with the panel open or closed and never opens it: the model asks for its
     * New entry tab (taken when the panel is open) and adds one line naming the chat to the body, after what the person typed there. The title and the context switch are left alone.
     *
     * `todo.signIn` is the one way in: it takes the sign-in of `todo.py` (stored in the user folder, no request) when there is one and the address
     * field is empty or names its store, else starts `TodoSession`'s flow with `loginAddress`; with neither it says what to do. Over a sign-in the
     * store rejected, the CLI's counts only with another token and an empty field means the rejected store. The field is filled for
     * the person (never over typed text) when the panel opens signed out and when the sign-in goes away. `Update` shows the flow's code and page and
     * opens the page once (only when the flow says it is the store's own), and a panel that closes cancels a flow that runs.
     */
    class TodoPanelModel : public IPanelModel, public SubscriptionHolder {
        BE_CLASS(TodoPanelModel)
    public:
        TodoPanelModel() = default;
        ~TodoPanelModel() override;

        void Initialize() override;
        [[nodiscard]] TypedRef GetObject() override;
        void Update() override;
        void OnOpenChanged(bool open) override;
        bool RunCommand(StringView id, StringView argument) override;

        /// The clock of the retry delay, in seconds; a test sets its own
        using ClockFn = double (*)();
        void SetClock(ClockFn clock);

        /// Opens a page of the sign-in; the default is OpenTodoUrl. A test sets its own, which must outlive the model
        using UrlOpener = String (*)(StringView url);
        void SetUrlOpener(UrlOpener opener);

        /// The file of `todo.py login` that `todo.signIn` looks at; empty (the default) is the process environment's, as `ImportTodoCliLogin` says. A test sets its own
        void SetCliLoginPath(Path file);

        /// The folder of `todo-login.json` and `todo-outbox.json`; `EditorUserDirectory()` unless a test sets another before Initialize
        void SetUserDirectory(Path directory);

        /// Reads this history instead of the one of the logger's sink (a test); it must outlive the model
        void SetHistory(LogHistory* history);

        /// The control service `editor_context` is registered on; `CoreManager`'s unless a test sets another before Initialize. It must outlive the model
        void SetControl(ControlService* control);

        [[nodiscard]] const TodoPanelView& GetView() const {
            return _view;
        }

        [[nodiscard]] const TodoOutbox& GetOutbox() const {
            return _outbox;
        }

    private:
        void OnNodeSelected(const SceneNodeSelectedEvent& event);
        void OnSelectionChanged(const SceneSelectionChangedEvent& event);
        void OnAssetSelected(const AssetSelectedEvent& event);
        void OnNewEntryRequest(const TodoNewEntryRequestEvent& event);
        void OnImGuiNewFrame(const RenderEvents::ImGuiNewFrameEvent& event);

        [[nodiscard]] double Now() const;

        /// A sign-in is read again only while no request is in flight (see the definition)
        void ReloadSignInUnlessBusy();
        void HandleSubmitResult();
        void SendNextWaiting();
        bool SendItem(StringView id);
        void Send();
        /// @p refusal is why the entry is refused; @p forgetSent says no try of it can have reached the store
        void Refuse(const String& id, const String& refusal, bool forgetSent);
        /// The entry whose id the store holds goes on under the next one; @p renames is how often that was done
        void RenameTakenEntry(const String& id, uint32_t renames);
        void SendNow(StringView id);
        void Edit(StringView id);
        /// The form is no longer the edit of a refused entry
        void EndEdit();
        /// The context sent and shown is that of the edited entry's first filing
        [[nodiscard]] bool KeepsContext() const;
        void Discard(StringView id);
        void UseCliLogin(const TodoLogin& login);
        /// Puts the CLI login's store, else the last one this editor run had, into an empty address field
        void FillLoginAddress();
        void SignIn();
        void OpenSignInPage();
        void RebuildSignIn();
        void ClearForm();

        /// Takes `todo-outbox.json` as it is now; a failure is the notice, leaves the list as it was, stops new entries until a read works and is false
        bool ReadOutbox();
        /// Makes @p outbox, as the file holds it, the model's list
        void TakeOutbox(TodoOutbox outbox);
        /// Makes @p change on the file as it is now and takes the result. On an error nothing was written and the list is as it was
        [[nodiscard]] std::expected<void, String> ChangeOutbox(TodoOutboxChange change);
        /// ChangeOutbox() for a change that cannot be taken back: a failure is the notice and the change is made on the list alone. @p removedId
        /// is the entry the change takes out, empty for none
        void ChangeOutboxOrKeep(FunctionRef<void(TodoOutbox&)> change, StringView removedId);
        /// Takes out of @p outbox what an earlier change could not take out of the file
        void DropUnwrittenRemovals(TodoOutbox& outbox) const;
        [[nodiscard]] bool IsTaken(StringView id) const;
        [[nodiscard]] bool FormIsEmpty() const;

        /// Takes what the controls wrote; true when a field of the form changed
        bool TakeFormChanges();
        void RebuildLists();
        void RebuildTagHint();
        /// The context object as text, from what the editor knows now: reads the selection, so never in a settled frame
        [[nodiscard]] String MakeContext();
        void RebuildPreview();
        [[nodiscard]] bool ContextKeyMoved();
        /// Looks at the log records added since the last look for one the context would hold
        void NoteNewLogRecords();

        TodoPanelView _view;
        TodoOutbox _outbox;
        Path _userDirectory;
        bool _userDirectorySet = false;
        ClockFn _clock = nullptr;
        TodoContextSource _source;
        ControlService* _control = nullptr;
        /// The service `editor_context` was registered on, to end it
        ControlService* _registeredOn = nullptr;
        bool _open = false;
        UrlOpener _opener = nullptr;
        /// Why the page could not be opened, shown under the flow's sentence while it runs
        String _pageNote;
        String _seenLoginAddress;
        Path _cliLoginPath;
        /// The store the session was last signed in to in this run, for the address field after the sign-in is gone
        String _lastStoreAddress;
        uint32_t _seenSignInVersion = 0;
        /// False when the outbox file could not be read: nothing is queued, so nothing overwrites it
        bool _outboxUsable = true;

        // The sending
        String _sendingId;
        /// Held while this editor's request is on its way (kTodoSendLockFile)
        Optional<EditorFileLock> _sendLock;
        /// The entry on its way had a try before it that may have reached the store
        bool _sendingWasSent = false;
        /// By the id an entry got here: how often it was renamed
        HashMap<String, uint32_t> _idRenames;
        /// When the last try to send found another editor sending or no readable file
        Optional<double> _sendBlockedAt;
        bool _submitOffline = false;
        bool _hasTried = false;
        double _lastTry = 0.0;
        /// The refused entry the form holds a copy of; empty when none
        String _editingId;
        /// And the context it was filed with
        String _editingContext;
        /// Ids the person took back for editing: the store may hold them, so the next entry of that title gets another
        Vector<String> _retiredIds;
        /// Entries that left the list and not the file, since writing failed: the next change removes them, so they never come back
        Vector<String> _unwrittenRemovals;
        String _notice;

        // What the view was made from
        uint32_t _seenSessionVersion = 0;
        uint32_t _seenOutboxVersion = 0;
        TodoState _seenState = TodoState::NoSignIn;
        String _seenStatusText;
        bool _seenRejected = false;
        /// The areas of the last answer, kept while the session is reloaded; with none read yet, the one area the form may still name
        Vector<TodoArea> _knownAreas;
        bool _dirty = true;
        bool _listsBuilt = false;
        String _seenTitle;
        String _seenBody;
        String _seenTags;
        bool _seenAttach = true;
        String _modelArea;
        bool _areaChosen = false;

        // What the context was made from
        /// Something the preview shows changed outside the keys Update compares (a selection event, the asset)
        bool _contextStale = true;
        bool _previewAttach = true;
        bool _previewKept = false;
        const LogHistory* _seenHistory = nullptr;
        uint64_t _seenHistoryVersion = 0;
        uint64_t _seenLogSequence = 0;
        /// A record the preview does not show yet
        bool _logPending = false;
        double _previewAt = 0.0;
        uint32_t _seenCaptureSerial = 0;
        PoolString _seenGame;
        PoolString _seenScene;
        bool _previewBuilt = false;
    };

}  // namespace BECore
