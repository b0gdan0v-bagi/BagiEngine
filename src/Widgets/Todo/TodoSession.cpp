#include "TodoSession.h"

#include <BECore/Text/UrlText.h>
#include <Widgets/Todo/TodoChangeSignal.h>
#include <Widgets/Todo/TodoStoreJson.h>
#include <Widgets/Todo/TodoText.h>

namespace BECore {

    namespace {

        constexpr StringView kAreasPath = "/api/v1/areas";
        constexpr StringView kTagsPath = "/api/v1/tags";
        constexpr StringView kEntriesPath = "/api/v1/entries";
        constexpr int kStatusOk = 200;
        constexpr int kStatusCreated = 201;
        constexpr int kStatusNotModified = 304;
        constexpr int kStatusUnauthorized = 401;
        constexpr int kStatusForbidden = 403;
        constexpr int kStatusRequestTimeout = 408;
        constexpr int kStatusConflict = 409;
        constexpr int kStatusTooManyRequests = 429;
        constexpr int kFirstClientError = 400;
        constexpr int kFirstServerError = 500;

        /// The store says it did not take the request. A 408 does not say so: the request may have arrived
        bool IsNotTaken(int status) {
            return status >= kFirstClientError && status < kFirstServerError && status != kStatusRequestTimeout;
        }

        /// A no that a later try would get again; "too slow" and "too many" are not one
        bool IsRefusal(int status) {
            return IsNotTaken(status) && status != kStatusTooManyRequests;
        }

        /// What the store said no with: its `detail`, and the status either way
        String DescribeAnswer(const TodoReply& reply) {
            const String detail = ParseTodoRefusal(reply.body);
            return detail.empty() ? Format("the store answered {}", reply.status) : Format("{} (the store answered {})", detail, reply.status);
        }

        String MakeEntriesPath() {
            return Format("{}?status={}&body=true", kEntriesPath, kTodoOpenStatuses);
        }

        bool SameAreas(const Vector<TodoArea>& left, const Vector<TodoArea>& right) {
            return std::equal(left.begin(), left.end(), right.begin(), right.end(),
                              [](const TodoArea& a, const TodoArea& b) { return a.id == b.id && a.title == b.title && a.stopped == b.stopped && a.held == b.held; });
        }

        bool SameTags(const Vector<TodoTag>& left, const Vector<TodoTag>& right) {
            return std::equal(left.begin(), left.end(), right.begin(), right.end(), [](const TodoTag& a, const TodoTag& b) { return a.name == b.name && a.entries == b.entries && a.live == b.live; });
        }

        bool SameSignIn(const TodoLogin& left, const TodoLogin& right) {
            return left.url == right.url && left.name == right.name && left.token.Reveal() == right.token.Reveal();
        }

    }  // namespace

    void TodoSession::SetTransport(UniquePtr<ITodoTransport> transport) {
        Drop("the connection to the store was replaced");
        ForgetEvents();
        _transport = std::move(transport);
        _etag.clear();
        _signInRejected = false;
        if (_login) {
            SetState(TodoState::Idle, {});
        }
    }

    void TodoSession::SetUserDirectory(Path directory) {
        _userDirectory = std::move(directory);
    }

    void TodoSession::ReloadSignIn() {
        auto read = ReadTodoLogin(_userDirectory);
        // The same sign-in read again, as when the panel opens: what was read with it and what the store said about it stay
        if (_step == TodoStep::None && _login && read && *read && SameSignIn(*_login, **read)) {
            _login = std::move(**read);
            return;
        }
        Drop("the sign-in changed");
        ForgetEvents();
        ClearRows();
        _login.reset();
        _signInRejected = false;
        if (!read) {
            SetState(TodoState::NoSignIn, std::move(read.error()));
            return;
        }
        if (!*read) {
            SetState(TodoState::NoSignIn, {});
            return;
        }
        _login = std::move(**read);
        SetState(TodoState::Idle, {});
    }

    void TodoSession::Refresh() {
        if (!_login) {
            return;
        }
        if (_step != TodoStep::None) {
            // A refresh the outbox asks for (to learn a new id) must not be lost to a poll or a history read
            _refreshAfter = _refreshAfter || _polling || _step == TodoStep::Events;
            return;
        }
        SetState(TodoState::Loading, {});
        Begin(TodoStep::Areas, TodoMethod::Get, kAreasPath, {}, {});
    }

    void TodoSession::Poll() {
        if (!_login || _step != TodoStep::None) {
            return;
        }
        if (_etag.empty()) {
            Refresh();
            return;
        }
        Begin(TodoStep::Entries, TodoMethod::Get, MakeEntriesPath(), {}, _etag);
        _polling = true;
    }

    bool TodoSession::RequestEvents(StringView id) {
        if (!_login || id.empty() || _step != TodoStep::None) {
            return false;
        }
        _eventsId = String(id);
        _eventsText.clear();
        _events.clear();
        _eventsState = TodoEventsState::Loading;
        _eventsVersion = 0;
        for (const TodoEntry& entry : _entries) {
            if (entry.id == id) {
                _eventsVersion = entry.version;
                break;
            }
        }
        Begin(TodoStep::Events, TodoMethod::Get, Format("{}/{}/events", kEntriesPath, PercentEncode(id)), {}, {});
        return true;
    }

    std::expected<void, String> TodoSession::SubmitNewEntry(const TodoNewEntry& entry) {
        if (!_login) {
            return std::unexpected(String("there is no sign-in"));
        }
        if (_step != TodoStep::None) {
            return std::unexpected(String("another request to the store is on its way"));
        }
        _submittedId = entry.id;
        _submitResult.reset();
        Begin(TodoStep::Submit, TodoMethod::Post, kEntriesPath, WriteTodoNewEntry(entry), {});
        return {};
    }

    Optional<TodoSubmitResult> TodoSession::TakeSubmitResult() {
        Optional<TodoSubmitResult> result = std::move(_submitResult);
        _submitResult.reset();
        return result;
    }

    std::expected<void, String> TodoSession::StartSignIn(StringView address) {
        if (_login && !_signInRejected) {
            return std::unexpected(String("You are signed in already: delete todo-login.json in the editor's folder to sign in as someone else"));
        }
        if (_step != TodoStep::None) {
            return std::unexpected(String("another request to the store is on its way"));
        }
        if (_userDirectory.Empty()) {
            return std::unexpected(String("There is no folder to keep the sign-in in"));
        }
        const auto saved = ReadTodoLogin(_userDirectory);
        if (!saved) {
            return std::unexpected(saved.error());
        }
        // The rejected one may be written over; one another editor has saved since may not
        if (*saved && !IsRejectedToken((*saved)->token)) {
            return std::unexpected(String("A sign-in is saved in the editor's folder already"));
        }
        if (auto begun = _signIn.Begin(address); !begun) {
            return begun;
        }
        BeginAt(TodoStep::LoginStart, TodoMethod::Post, _signIn.GetAddress(), TodoSecret(), kTodoLoginStartPath, MakeTodoLoginStartBody(kTodoSignInHostLabel), {});
        return {};
    }

    void TodoSession::CancelSignIn() {
        if (!_signIn.IsRunning()) {
            return;
        }
        if (_step == TodoStep::LoginStart || _step == TodoStep::LoginPoll) {
            if (_transport) {
                _transport->Cancel();
            }
            _step = TodoStep::None;
        }
        _signIn.Cancel();
    }

    void TodoSession::Update() {
        if (_step == TodoStep::None && !_signIn.IsRunning()) {
            return;
        }
        while (Optional<TodoReply> reply = GetTransport().TakeReply()) {
            if (_step != TodoStep::None && reply->tag == _tag) {
                OnReply(std::move(*reply));
            }
        }
        if (_step == TodoStep::None && _signIn.GetPhase() == TodoSignInPhase::Waiting) {
            const double now = Now();
            _signIn.Expire(now);
            if (_signIn.ShouldPoll(now)) {
                SendPoll();
            }
        }
    }

    void TodoSession::SendPoll() {
        BeginAt(TodoStep::LoginPoll, TodoMethod::Post, _signIn.GetAddress(), TodoSecret(), kTodoLoginPollPath, _signIn.MakePollBody(), {});
        _signIn.OnPollSent();
    }

    double TodoSession::Now() const {
        return _clock != nullptr ? _clock() : TodoSteadySeconds();
    }

    void TodoSession::Begin(TodoStep step, TodoMethod method, StringView path, String body, String etag) {
        BeginAt(step, method, _login->url, _login->token, path, std::move(body), std::move(etag));
    }

    void TodoSession::BeginAt(TodoStep step, TodoMethod method, StringView address, TodoSecret token, StringView path, String body, String etag) {
        TodoRequest request;
        request.tag = ++_tag;
        request.method = method;
        request.address = String(address);
        request.token = std::move(token);
        request.path = String(path);
        request.body = std::move(body);
        request.etag = std::move(etag);
        _step = step;
        GetTransport().Start(std::move(request));
    }

    void TodoSession::Drop(StringView reason) {
        _polling = false;
        _refreshAfter = false;
        _signIn.Cancel();
        if (_step == TodoStep::None) {
            return;
        }
        if (_transport) {
            _transport->Cancel();
        }
        if (_step == TodoStep::Submit) {
            _submitResult = TodoSubmitResult{std::move(_submittedId), TodoSubmitKind::Offline, String(reason)};
        }
        if (_step == TodoStep::Events) {
            ForgetEvents();
        }
        _step = TodoStep::None;
    }

    void TodoSession::ForgetEvents() {
        _eventsState = TodoEventsState::None;
        _eventsId.clear();
        _eventsText.clear();
        _events.clear();
        _eventsVersion = 0;
    }

    void TodoSession::ClearRows() {
        if (!_entries.empty() || !_areas.empty() || !_tags.empty()) {
            ++_version;
        }
        _entries.clear();
        _areas.clear();
        _tags.clear();
        _etag.clear();
    }

    void TodoSession::OnReply(TodoReply reply) {
        const TodoStep step = std::exchange(_step, TodoStep::None);
        _polling = false;
        switch (step) {
            case TodoStep::Areas:
                OnAreas(reply);
                break;
            case TodoStep::Tags:
                OnTags(reply);
                break;
            case TodoStep::Entries:
                OnEntries(std::move(reply));
                break;
            case TodoStep::Submit:
                OnSubmit(reply);
                break;
            case TodoStep::Events:
                OnEvents(reply);
                break;
            case TodoStep::LoginStart:
                OnLoginStart(reply);
                break;
            case TodoStep::LoginPoll:
                OnLoginPoll(reply);
                break;
            case TodoStep::None:
                break;
        }
        if (std::exchange(_refreshAfter, false)) {
            Refresh();
        }
    }

    void TodoSession::OnAreas(const TodoReply& reply) {
        if (reply.failure != TodoFailure::None || reply.status != kStatusOk) {
            // A token that may not even list its areas speaks for nobody
            if (reply.failure == TodoFailure::None && reply.status == kStatusForbidden) {
                RejectSignIn(reply);
            } else {
                FailRefresh(reply);
            }
            return;
        }
        _signInRejected = false;
        if (auto areas = ParseTodoAreas(reply.body)) {
            if (!SameAreas(_areas, areas->rows)) {
                _areas = std::move(areas->rows);
                ++_version;
            }
        } else {
            LOG_WARNING("Todo store: the areas are not understood: {}", areas.error());
        }
        Begin(TodoStep::Tags, TodoMethod::Get, kTagsPath, {}, {});
    }

    void TodoSession::OnTags(const TodoReply& reply) {
        if (reply.failure != TodoFailure::None || reply.status != kStatusOk) {
            FailRefresh(reply);
            return;
        }
        auto tags = ParseTodoTags(reply.body);
        if (!tags) {
            LOG_WARNING("Todo store: the tags are not understood: {}", tags.error());
            SetState(TodoState::Offline, Format("the answer of the store is not understood: {}", tags.error()));
            return;
        }
        if (!SameTags(_tags, tags->rows)) {
            _tags = std::move(tags->rows);
            ++_version;
        }
        Begin(TodoStep::Entries, TodoMethod::Get, MakeEntriesPath(), {}, _etag);
    }

    void TodoSession::OnEntries(TodoReply reply) {
        if (reply.failure == TodoFailure::None && reply.status == kStatusNotModified) {
            SetState(TodoState::Ready, {});
            return;
        }
        if (reply.failure != TodoFailure::None || reply.status != kStatusOk) {
            FailRefresh(reply);
            return;
        }
        auto entries = ParseTodoEntries(reply.body);
        if (!entries) {
            LOG_WARNING("Todo store: the entries are not understood: {}", entries.error());
            SetState(TodoState::Offline, Format("the answer of the store is not understood: {}", entries.error()));
            return;
        }
        _entries = std::move(entries->rows);
        _etag = std::move(reply.etag);
        ++_version;
        SetState(TodoState::Ready, {});
    }

    void TodoSession::OnSubmit(const TodoReply& reply) {
        TodoSubmitResult result;
        result.id = std::move(_submittedId);
        result.mayBeStored = reply.failure != TodoFailure::None || !IsNotTaken(reply.status);
        if (reply.failure != TodoFailure::None) {
            result.kind = TodoSubmitKind::Offline;
            result.text = reply.text;
        } else if (reply.status == kStatusOk || reply.status == kStatusCreated) {
            // Only an entry says the store has it: a proxy, a maintenance page or another site answers 200 too
            if (const auto stored = ParseTodoEntry(reply.body)) {
                result.id = stored->id;
            } else {
                result.kind = TodoSubmitKind::Offline;
                result.text = Format("the answer of the store is not understood: {}", stored.error());
            }
        } else if (reply.status == kStatusUnauthorized) {
            result.kind = TodoSubmitKind::SignInRejected;
            result.text = DescribeAnswer(reply);
            RejectSignIn(reply);
        } else if (reply.status == kStatusConflict) {
            result.kind = TodoSubmitKind::IdTaken;
            result.text = DescribeAnswer(reply);
        } else if (IsRefusal(reply.status)) {
            result.kind = TodoSubmitKind::Refused;
            result.text = DescribeAnswer(reply);
        } else {
            result.kind = TodoSubmitKind::Offline;
            result.text = Format("the store answered {}", reply.status);
        }
        _submitResult = std::move(result);
    }

    void TodoSession::OnEvents(const TodoReply& reply) {
        _eventsState = TodoEventsState::Failed;
        if (reply.failure != TodoFailure::None) {
            _eventsText = reply.text;
        } else if (reply.status == kStatusOk) {
            auto events = ParseTodoEvents(reply.body);
            if (events) {
                _events = std::move(events->rows);
                _eventsState = TodoEventsState::Ready;
            } else {
                _eventsText = Format("the answer of the store is not understood: {}", events.error());
            }
        } else if (reply.status == kStatusUnauthorized) {
            _eventsText = DescribeAnswer(reply);
            RejectSignIn(reply);
        } else if (IsRefusal(reply.status)) {
            _eventsText = DescribeAnswer(reply);
        } else {
            _eventsText = Format("the store answered {}", reply.status);
        }
    }

    void TodoSession::OnLoginStart(const TodoReply& reply) {
        if (reply.failure == TodoFailure::Cancelled) {
            _signIn.Cancel();
        } else if (reply.failure != TodoFailure::None) {
            _signIn.OnTransportFailure(reply.text);
        } else {
            _signIn.OnStarted(reply.status, reply.body, Now());
        }
    }

    void TodoSession::OnLoginPoll(const TodoReply& reply) {
        if (reply.failure == TodoFailure::Cancelled) {
            _signIn.Cancel();
        } else if (reply.failure != TodoFailure::None) {
            _signIn.OnTransportFailure(reply.text);
        } else {
            _signIn.OnPolled(reply.status, reply.body, Now());
        }
        if (_signIn.GetPhase() == TodoSignInPhase::Done) {
            FinishSignIn();
        }
    }

    void TodoSession::FinishSignIn() {
        const Optional<TodoLogin> login = _signIn.TakeLogin();
        if (!login) {
            return;
        }
        // The file first: a token that is not on disk is lost, and the flow says so instead of a sign-in that is gone at the next start
        if (const auto written = WriteTodoLogin(_userDirectory, *login); !written) {
            _signIn.OnSaveFailed(written.error());
            return;
        }
        // Allowed anew, so nothing said about the sign-in before holds, even for a store that issues the same token
        _login.reset();
        ReloadSignIn();
        ++_version;
        Refresh();
    }

    void TodoSession::FailRefresh(const TodoReply& reply) {
        if (reply.failure == TodoFailure::Cancelled) {
            SetState(TodoState::Idle, {});
        } else if (reply.failure != TodoFailure::None) {
            SetState(TodoState::Offline, reply.text);
        } else if (reply.status == kStatusUnauthorized) {
            RejectSignIn(reply);
        } else if (IsRefusal(reply.status)) {
            SetState(TodoState::Refused, DescribeAnswer(reply));
        } else {
            SetState(TodoState::Offline, Format("the store answered {}", reply.status));
        }
    }

    void TodoSession::RejectSignIn(const TodoReply& reply) {
        _signInRejected = true;
        SetState(TodoState::Refused, DescribeAnswer(reply));
    }

    void TodoSession::SetState(TodoState state, String text) {
        _state = state;
        _statusText = std::move(text);
    }

    ITodoTransport& TodoSession::GetTransport() {
        if (!_transport) {
            _transport = MakeDesktopTodoTransport();
        }
        return *_transport;
    }

}  // namespace BECore
