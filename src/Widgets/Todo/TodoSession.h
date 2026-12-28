#pragma once

#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/Singleton.h>
#include <Widgets/Todo/TodoLogin.h>
#include <Widgets/Todo/TodoSignIn.h>
#include <Widgets/Todo/TodoStoreTypes.h>
#include <Widgets/Todo/TodoTransport.h>
#include <cstdint>
#include <expected>

namespace BECore {

    /// What the tab says about the store: the person is not signed in, nothing asked yet, a refresh is on its way, the rows are the store's
    /// latest, the store did not answer, the store said no
    CORE_ENUM(TodoState, uint8_t, NoSignIn, Idle, Loading, Ready, Offline, Refused)

    /// Done: the store answered with the entry. SignInRejected: the store takes the token no more, so the entry waits for another sign-in.
    /// IdTaken: the store holds an entry with the id sent
    CORE_ENUM(TodoSubmitKind, uint8_t, Done, Offline, Refused, SignInRejected, IdTaken)

    /// How the one new entry sent ended
    struct TodoSubmitResult {
        /// The entry's id: the store's when it said one, else the one sent
        String id;
        TodoSubmitKind kind = TodoSubmitKind::Done;
        /// For anything but Done: a sentence for the person, the store's `detail` when it gave one. Never the token
        String text;
        /// False only when the store answered that it did not take the entry (a 4xx but 408); else it may hold it
        bool mayBeStored = true;
    };

    /// The statuses a refresh asks for (a comma list, as `todo.py list --status`; a blank is `%20`): everything but `closed`
    inline constexpr StringView kTodoOpenStatuses = "open,in%20progress,review,deferred";

    /// What a request in flight is for
    CORE_ENUM(TodoStep, uint8_t, None, Areas, Tags, Entries, Submit, Events, LoginStart, LoginPoll)

    /// The history of one entry: not asked, on its way, read, or not readable (a history that does not load is no sign the store is offline)
    CORE_ENUM(TodoEventsState, uint8_t, None, Loading, Ready, Failed)

    /**
     * @brief The editor's one view of the todo store: who is signed in, the areas and entries last read, the one request in flight.
     *
     * A Singleton, so it outlives the panel, a mode switch and the panel's model (which may not exist while the window is closed).
     * Main thread only; the transport does the waiting (`ITodoTransport`) and the session polls it in Update(), once per frame. Nothing is
     * sent without a sign-in. **One request at a time:** a Refresh() while a request is on its way does nothing and SubmitNewEntry() says so.
     * A reply carries the tag of its request, so one that arrives after ReloadSignIn() or SetTransport() is dropped.
     *
     * The sign-in of the editor (StartSignIn(): the device code flow of TodoSignInFlow) is driven here, through the same transport and the same
     * one request slot; its two requests carry no token. It needs no sign-in and refuses to start over one the store has not rejected.
     *
     * A 401 to any signed request, or a 403 to the areas request, rejects the sign-in: the state is Refused and IsSignInRejected() is set until
     * the sign-in is read again or the areas are answered. 408 and 429 are Offline, not a refusal.
     *
     * An Update() with nothing in flight allocates nothing; the rows are replaced only by a 200 that parses, and GetVersion() moves only
     * then (a panel rebuilds its labels when it changes).
     */
    class TodoSession : public Singleton<TodoSession> {
    public:
        TodoSession() = default;
        ~TodoSession() override = default;

        /// Takes the place of the desktop's transport (made on the first request when none is set): a request in flight is cancelled and
        /// forgotten
        void SetTransport(UniquePtr<ITodoTransport> transport);

        /// The editor's user folder, where `todo-login.json` is (`EditorUserDirectory()`)
        void SetUserDirectory(Path directory);

        /// Reads `todo-login.json` again. No file, or one that cannot be used, is NoSignIn (GetStatusText() says which); a changed sign-in clears the
        /// rows and the request in flight, since they were another person's or another store's. The same one with no request in flight changes
        /// nothing: the rows, the ETag, the state and a rejection stay
        void ReloadSignIn();

        /// Asks for the areas, the tags, then for the entries of the open statuses with the `ETag` of the last answer. A 304 changes nothing. Nothing
        /// happens without a sign-in or while a refresh or a submit is in flight; during a poll or a history read it is remembered and runs
        /// when that reply is taken
        void Refresh();

        /// Asks the entries alone with the `ETag` of the last answer, for a panel that is open: the state never goes to Loading (the line does not
        /// flicker), a 304 changes nothing and moves no version. Before the first load it is a Refresh(). Nothing happens without a sign-in or while a
        /// request is in flight. A Refresh() that comes while the poll is on its way runs when its reply is taken
        void Poll();

        /// Asks for the history of one entry (`GET /api/v1/entries/<id>/events`). False when it was not asked (no sign-in, an empty id, a request in
        /// flight): the caller asks again. It never changes the rows, and GetState() only when the store rejects the sign-in
        [[nodiscard]] bool RequestEvents(StringView id);

        /// Sends one new entry. The error says why it was not sent (no sign-in, a request in flight); the outcome of a sent one is
        /// TakeSubmitResult()
        [[nodiscard]] std::expected<void, String> SubmitNewEntry(const TodoNewEntry& entry);

        /// The outcome of the entry sent last, once; none while it is on its way. A request dropped by ReloadSignIn() or SetTransport() ends as Offline
        [[nodiscard]] Optional<TodoSubmitResult> TakeSubmitResult();

        /// Starts the device code flow against the store at @p address (CheckTodoAddress). The error says why not: signed in already with a sign-in
        /// that is not rejected, a request in flight, a flow running, no user folder, a `todo-login.json` that cannot be used (refused first: the
        /// person must not spend the browser step on a token that cannot be saved) or a bad address; no request is made then. The page is opened by
        /// the caller (GetSignIn())
        [[nodiscard]] std::expected<void, String> StartSignIn(StringView address);

        /// Ends a running flow and forgets its request; a reply that arrives later is dropped
        void CancelSignIn();

        [[nodiscard]] const TodoSignInFlow& GetSignIn() const {
            return _signIn;
        }

        /// The caller's tell of a page it opened (or tried to), so GetSignIn().ShouldOpenPage() ends
        void OnSignInPageOpened() {
            _signIn.OnPageOpened();
        }

        /// The clock of the flow's poll and expiry, in seconds (default TodoSteadySeconds); a test sets its own
        using ClockFn = double (*)();
        void SetClock(ClockFn clock) {
            _clock = clock;
        }

        /// Takes the replies of the transport and runs the sign-in flow; once per frame
        void Update();

        [[nodiscard]] TodoState GetState() const {
            return _state;
        }

        /// The store takes the token of this sign-in no more: nothing is to be sent by itself, and another sign-in may replace it
        [[nodiscard]] bool IsSignInRejected() const {
            return _signInRejected;
        }

        /// Whether @p token is the one the store rejected: signing in with it again would change nothing
        [[nodiscard]] bool IsRejectedToken(const TodoSecret& token) const {
            return _signInRejected && _login && _login->token.Reveal() == token.Reveal();
        }

        /// The sentence behind Offline, Refused and NoSignIn; empty otherwise
        [[nodiscard]] const String& GetStatusText() const {
            return _statusText;
        }

        /// Who is signed in and where the store is, for the line the tab shows; empty without a sign-in. The token has no accessor
        [[nodiscard]] StringView GetPersonName() const {
            return _login ? StringView(_login->name) : StringView();
        }

        [[nodiscard]] StringView GetStoreAddress() const {
            return _login ? StringView(_login->url) : StringView();
        }

        /// A request is in flight or a sign-in flow runs (a reload of the sign-in file would end it)
        [[nodiscard]] bool IsBusy() const {
            return _step != TodoStep::None || _signIn.IsRunning();
        }

        [[nodiscard]] const Vector<TodoEntry>& GetEntries() const {
            return _entries;
        }

        [[nodiscard]] const Vector<TodoArea>& GetAreas() const {
            return _areas;
        }

        /// The tags the store has, as of the last refresh
        [[nodiscard]] const Vector<TodoTag>& GetTags() const {
            return _tags;
        }

        [[nodiscard]] TodoEventsState GetEventsState() const {
            return _eventsState;
        }

        /// The entry the events are of (or are asked for); empty while none
        [[nodiscard]] const String& GetEventsId() const {
            return _eventsId;
        }

        /// The history as the store gives it, oldest first; empty unless GetEventsState() is Ready
        [[nodiscard]] const Vector<TodoEvent>& GetEvents() const {
            return _events;
        }

        /// For Failed: the store's `detail` or the failure, never a body
        [[nodiscard]] const String& GetEventsText() const {
            return _eventsText;
        }

        /// The `version` the entry had in the list when the history was asked (0 when it was not in it), to tell a history gone stale
        [[nodiscard]] int64_t GetEventsVersion() const {
            return _eventsVersion;
        }

        /// Moves each time the rows, the areas or the tags change
        [[nodiscard]] uint32_t GetVersion() const {
            return _version;
        }

    private:
        void Begin(TodoStep step, TodoMethod method, StringView path, String body, String etag);
        void BeginAt(TodoStep step, TodoMethod method, StringView address, TodoSecret token, StringView path, String body, String etag);
        void SendPoll();
        void OnLoginStart(const TodoReply& reply);
        void OnLoginPoll(const TodoReply& reply);
        void FinishSignIn();
        [[nodiscard]] double Now() const;
        void Drop(StringView reason);
        void ClearRows();
        void OnReply(TodoReply reply);
        void OnAreas(const TodoReply& reply);
        void OnTags(const TodoReply& reply);
        void OnEntries(TodoReply reply);
        void OnSubmit(const TodoReply& reply);
        void OnEvents(const TodoReply& reply);
        void ForgetEvents();
        /// Ends a refresh that got no usable answer: the state and the sentence
        void FailRefresh(const TodoReply& reply);
        void RejectSignIn(const TodoReply& reply);
        void SetState(TodoState state, String text);
        ITodoTransport& GetTransport();

        UniquePtr<ITodoTransport> _transport;
        Path _userDirectory;
        Optional<TodoLogin> _login;
        bool _signInRejected = false;
        TodoState _state = TodoState::NoSignIn;
        String _statusText;
        Vector<TodoEntry> _entries;
        Vector<TodoArea> _areas;
        Vector<TodoTag> _tags;
        String _etag;
        uint32_t _version = 0;
        TodoStep _step = TodoStep::None;
        uint32_t _tag = 0;
        /// The id of the entry sent, until its outcome is known
        String _submittedId;
        Optional<TodoSubmitResult> _submitResult;
        /// The Entries step in flight is a poll, not a refresh
        bool _polling = false;
        /// A Refresh() came while a poll or a history read was in flight
        bool _refreshAfter = false;
        TodoEventsState _eventsState = TodoEventsState::None;
        String _eventsId;
        String _eventsText;
        Vector<TodoEvent> _events;
        int64_t _eventsVersion = 0;
        TodoSignInFlow _signIn;
        ClockFn _clock = nullptr;
    };

}  // namespace BECore
