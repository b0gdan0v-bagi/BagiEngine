#pragma once

#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/Singleton.h>
#include <Widgets/Todo/TodoLogin.h>
#include <Widgets/Todo/TodoStoreTypes.h>
#include <Widgets/Todo/TodoTransport.h>
#include <cstdint>
#include <expected>

namespace BECore {

    /// What the tab says about the store: the person is not signed in, nothing asked yet, a refresh is on its way, the rows are the store's
    /// latest, the store did not answer, the store said no
    CORE_ENUM(TodoState, uint8_t, NoSignIn, Idle, Loading, Ready, Offline, Refused)

    CORE_ENUM(TodoSubmitKind, uint8_t, Done, Offline, Refused)

    /// How the one new entry sent ended
    struct TodoSubmitResult {
        /// The entry's id: the store's when it said one, else the one sent
        String id;
        TodoSubmitKind kind = TodoSubmitKind::Done;
        /// For Offline and Refused: a sentence for the person, the store's `detail` when it gave one. Never the token
        String text;
    };

    /// The statuses a refresh asks for (a comma list, as `todo.py list --status`; a blank is `%20`): everything but `closed`
    inline constexpr StringView kTodoOpenStatuses = "open,in%20progress,review,deferred";

    /// What a request in flight is for
    CORE_ENUM(TodoStep, uint8_t, None, Areas, Tags, Entries, Submit)

    /**
     * @brief The editor's one view of the todo store: who is signed in, the areas and entries last read, the one request in flight.
     *
     * A Singleton, so it outlives the panel, a mode switch and the panel's model (which may not exist while the window is closed).
     * Main thread only; the transport does the waiting (`ITodoTransport`) and the session polls it in Update(), once per frame. Nothing is
     * sent without a sign-in. **One request at a time:** a Refresh() while a request is on its way does nothing and SubmitNewEntry() says so.
     * A reply carries the tag of its request, so one that arrives after ReloadSignIn() or SetTransport() is dropped.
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

        /// Reads `todo-login.json` again. No file, or one that cannot be used, is NoSignIn (GetStatusText() says which); a sign-in clears the rows
        /// and the request in flight, since they were another person's or another store's
        void ReloadSignIn();

        /// Asks for the areas, the tags, then for the entries of the open statuses with the `ETag` of the last answer. A 304 changes nothing. Nothing
        /// happens without a sign-in or while a request is in flight
        void Refresh();

        /// Sends one new entry. The error says why it was not sent (no sign-in, a request in flight); the outcome of a sent one is
        /// TakeSubmitResult()
        [[nodiscard]] std::expected<void, String> SubmitNewEntry(const TodoNewEntry& entry);

        /// The outcome of the entry sent last, once; none while it is on its way. A request dropped by ReloadSignIn() or SetTransport() ends as Offline
        [[nodiscard]] Optional<TodoSubmitResult> TakeSubmitResult();

        /// Takes the replies of the transport; once per frame
        void Update();

        [[nodiscard]] TodoState GetState() const {
            return _state;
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

        [[nodiscard]] bool IsBusy() const {
            return _step != TodoStep::None;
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

        /// Moves each time the rows, the areas or the tags change
        [[nodiscard]] uint32_t GetVersion() const {
            return _version;
        }

    private:
        void Begin(TodoStep step, TodoMethod method, StringView path, String body, String etag);
        void Drop(StringView reason);
        void ClearRows();
        void OnReply(TodoReply reply);
        void OnAreas(const TodoReply& reply);
        void OnTags(const TodoReply& reply);
        void OnEntries(TodoReply reply);
        void OnSubmit(const TodoReply& reply);
        /// Ends a refresh that got no usable answer: the state and the sentence
        void FailRefresh(const TodoReply& reply);
        void SetState(TodoState state, String text);
        ITodoTransport& GetTransport();

        UniquePtr<ITodoTransport> _transport;
        Path _userDirectory;
        Optional<TodoLogin> _login;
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
    };

}  // namespace BECore
