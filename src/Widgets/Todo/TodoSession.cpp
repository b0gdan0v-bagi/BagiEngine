#include "TodoSession.h"

#include <Widgets/Todo/TodoStoreJson.h>

namespace BECore {

    namespace {

        constexpr StringView kAreasPath = "/api/v1/areas";
        constexpr StringView kTagsPath = "/api/v1/tags";
        constexpr StringView kEntriesPath = "/api/v1/entries";
        constexpr int kStatusOk = 200;
        constexpr int kStatusCreated = 201;
        constexpr int kStatusNotModified = 304;
        constexpr int kFirstClientError = 400;
        constexpr int kFirstServerError = 500;

        bool IsRefusal(int status) {
            return status >= kFirstClientError && status < kFirstServerError;
        }

        /// What the store said no with: its `detail`, and the status either way
        String DescribeAnswer(const TodoReply& reply) {
            const String detail = ParseTodoRefusal(reply.body);
            return detail.empty() ? Format("the store answered {}", reply.status) : Format("{} (the store answered {})", detail, reply.status);
        }

        /// One path segment: the unreserved characters of RFC 3986 stay, every other byte is `%XX`, so an id cannot add a segment or a query
        String EncodePathSegment(StringView text) {
            constexpr StringView kHexDigits = "0123456789ABCDEF";
            constexpr unsigned kNibbleBits = 4;
            constexpr unsigned kNibbleMask = 0xF;
            String out;
            out.reserve(text.size());
            for (const char c : text) {
                const bool plain = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '.' || c == '_' || c == '~';
                if (plain) {
                    out.push_back(c);
                    continue;
                }
                const unsigned byte = static_cast<unsigned char>(c);
                out.push_back('%');
                out.push_back(kHexDigits[byte >> kNibbleBits]);
                out.push_back(kHexDigits[byte & kNibbleMask]);
            }
            return out;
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

    }  // namespace

    void TodoSession::SetTransport(UniquePtr<ITodoTransport> transport) {
        Drop("the connection to the store was replaced");
        ForgetEvents();
        _transport = std::move(transport);
        _etag.clear();
        if (_login) {
            SetState(TodoState::Idle, {});
        }
    }

    void TodoSession::SetUserDirectory(Path directory) {
        _userDirectory = std::move(directory);
    }

    void TodoSession::ReloadSignIn() {
        Drop("the sign-in changed");
        ForgetEvents();
        ClearRows();
        _login.reset();
        auto read = ReadTodoLogin(_userDirectory);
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
        Begin(TodoStep::Events, TodoMethod::Get, Format("{}/{}/events", kEntriesPath, EncodePathSegment(id)), {}, {});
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

    void TodoSession::Update() {
        if (_step == TodoStep::None) {
            return;
        }
        while (Optional<TodoReply> reply = GetTransport().TakeReply()) {
            if (_step != TodoStep::None && reply->tag == _tag) {
                OnReply(std::move(*reply));
            }
        }
    }

    void TodoSession::Begin(TodoStep step, TodoMethod method, StringView path, String body, String etag) {
        TodoRequest request;
        request.tag = ++_tag;
        request.method = method;
        request.address = _login->url;
        request.token = _login->token;
        request.path = String(path);
        request.body = std::move(body);
        request.etag = std::move(etag);
        _step = step;
        GetTransport().Start(std::move(request));
    }

    void TodoSession::Drop(StringView reason) {
        _polling = false;
        _refreshAfter = false;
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
            case TodoStep::None:
                break;
        }
        if (std::exchange(_refreshAfter, false)) {
            Refresh();
        }
    }

    void TodoSession::OnAreas(const TodoReply& reply) {
        if (reply.failure != TodoFailure::None || reply.status != kStatusOk) {
            FailRefresh(reply);
            return;
        }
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
        if (reply.failure != TodoFailure::None) {
            result.kind = TodoSubmitKind::Offline;
            result.text = reply.text;
        } else if (reply.status == kStatusOk || reply.status == kStatusCreated) {
            if (const auto stored = ParseTodoEntry(reply.body)) {
                result.id = stored->id;
            }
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
        } else if (IsRefusal(reply.status)) {
            _eventsText = DescribeAnswer(reply);
        } else {
            _eventsText = Format("the store answered {}", reply.status);
        }
    }

    void TodoSession::FailRefresh(const TodoReply& reply) {
        if (reply.failure == TodoFailure::Cancelled) {
            SetState(TodoState::Idle, {});
        } else if (reply.failure != TodoFailure::None) {
            SetState(TodoState::Offline, reply.text);
        } else if (IsRefusal(reply.status)) {
            SetState(TodoState::Refused, DescribeAnswer(reply));
        } else {
            SetState(TodoState::Offline, Format("the store answered {}", reply.status));
        }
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
