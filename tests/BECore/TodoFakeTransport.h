#pragma once

#include <Common/Printers.h>
#include <Widgets/Todo/TodoSignIn.h>
#include <Widgets/Todo/TodoTransport.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    /// The token every request of a test carries; the fake store checks it is in the token field and in no other
    inline constexpr StringView kTodoTestToken = "todo-test-token-4711";

    /// What the fake store's sign-in hands out: the secret of the code (only `login/poll` carries it) and, once allowed, the token above
    inline constexpr StringView kTodoTestSecret = "todo-test-secret-0815";
    inline constexpr StringView kTodoTestCode = "ABCD-1234";
    inline constexpr StringView kTodoTestPage = "https://todo.example.org/app/login?code=ABCD-1234";
    inline constexpr StringView kTodoTestPerson = "Person";

    /**
     * A scripted todo store with no network: answers by path, gives `If-None-Match` its 304, can answer as Offline, can hold its answers
     * until Deliver(), and records every request it was asked.
     */
    class TodoFakeTransport final : public ITodoTransport {
    public:
        struct Seen {
            TodoMethod method = TodoMethod::Get;
            String address;
            String path;
            String body;
            String etag;
            bool carriedToken = false;
            /// Any token at all: a request of the sign-in flow carries none
            bool carriedAnyToken = false;
        };

        void Start(TodoRequest request) override {
            Seen seen{request.method, request.address, request.path, request.body, request.etag, request.token.Reveal() == kTodoTestToken, !request.token.Empty()};
            _seen.push_back(seen);
            if (_held) {
                _heldRequests.push_back(std::move(request));
                return;
            }
            _replies.push_back(Answer(request));
        }

        Optional<TodoReply> TakeReply() override {
            if (_replies.empty()) {
                return std::nullopt;
            }
            TodoReply reply = std::move(_replies.front());
            _replies.erase(_replies.begin());
            return reply;
        }

        void Cancel() override {
            ++_cancels;
            if (!_answersAfterCancel) {
                _heldRequests.clear();
            }
        }

        /// A cancel does not stop a held request from being answered later, as a real transport's reply may arrive after the cancel
        void AnswerAfterCancel() {
            _answersAfterCancel = true;
        }

        /// The entries answer: a new body is a new revision, so a new `ETag`
        void SetEntries(String body) {
            _entries = std::move(body);
            ++_revision;
        }

        void SetAreas(String body) {
            _areas = std::move(body);
        }

        void SetTags(String body) {
            _tags = std::move(body);
        }

        /// The status of the tags answer (a 4xx with `SetTags` as its body); 0 is 200
        void SetTagsStatus(int status) {
            _tagsStatus = status;
        }

        /// The history answer of any entry (`/api/v1/entries/<id>/events`); a status of 0 is 200
        void SetEvents(String body, int status = 0) {
            _events = std::move(body);
            _eventsStatus = status;
        }

        /// What a `POST` is answered with. Without it a `POST` is answered 201 with its own body, which is an entry: it has an id and a title
        void SetPostAnswer(int status, String body) {
            _postStatus = status;
            _postBody = std::move(body);
            _postEchoes = false;
        }

        /// The answer of the next `POST`, in order, before the standing one
        void PushPostAnswer(int status, String body) {
            _nextPosts.emplace_back(status, std::move(body));
        }

        /// Back to the answer of a store that takes every entry
        void EchoPosts() {
            _postStatus = 201;
            _postEchoes = true;
        }

        /// Every GET is answered with this status and body (an unauthorised answer, a failing store); 0 turns it off
        void SetGetStatus(int status, String body = {}) {
            _getStatus = status;
            _getBody = std::move(body);
        }

        /// The answer of `login/start`; the default is a good one (the code, the page, the secret, 600 s, 5 s)
        void SetLoginStart(int status, String body) {
            _loginStartStatus = status;
            _loginStartBody = std::move(body);
        }

        /// The next answer of `login/poll`, in order; with none left a poll is answered `pending`
        void PushLoginPoll(int status, String body) {
            _loginPolls.emplace_back(status, std::move(body));
        }

        /// The answer of a poll that allowed the code: the token and the name
        static String AllowedBody() {
            return Format(R"({{"token": "{}", "name": "{}"}})", kTodoTestToken, kTodoTestPerson);
        }

        void SetOffline(bool offline) {
            _offline = offline;
        }

        /// Holds the answers back until Deliver() (a request in flight)
        void Hold(bool held) {
            _held = held;
        }

        /// Answers the held requests now, in order
        void Deliver() {
            for (TodoRequest& request : _heldRequests) {
                _replies.push_back(Answer(request));
            }
            _heldRequests.clear();
        }

        [[nodiscard]] const Vector<Seen>& GetSeen() const {
            return _seen;
        }

        [[nodiscard]] size_t CountPath(StringView prefix) const {
            size_t count = 0;
            for (const Seen& seen : _seen) {
                count += StringView(seen.path).starts_with(prefix) ? 1 : 0;
            }
            return count;
        }

        [[nodiscard]] int GetCancels() const {
            return _cancels;
        }

        [[nodiscard]] String CurrentEtag() const {
            return Format("\"rev{}\"", _revision);
        }

        /// Every request carried the token in its token and nowhere else (the address, the path, the body, the `ETag`); a request of the
        /// sign-in flow carried none, and its secret only in the body of a poll
        void ExpectTokenOnlyWhereItBelongs() const {
            for (const Seen& seen : _seen) {
                if (StringView(seen.path).starts_with("/api/v1/login/")) {
                    EXPECT_FALSE(seen.carriedAnyToken) << seen.path;
                    EXPECT_EQ(StringView(seen.body).find(kTodoTestToken), StringView::npos) << seen.path;
                    EXPECT_EQ(StringView(seen.body).find(kTodoTestSecret) != StringView::npos, StringView(seen.path) == kTodoLoginPollPath) << seen.path;
                    continue;
                }
                EXPECT_TRUE(seen.carriedToken) << seen.path;
                for (const String* field : {&seen.address, &seen.path, &seen.body, &seen.etag}) {
                    EXPECT_EQ(StringView(*field).find(kTodoTestToken), StringView::npos) << *field;
                }
            }
        }

    private:
        TodoReply Answer(const TodoRequest& request) {
            TodoReply reply;
            reply.tag = request.tag;
            if (_offline) {
                reply.failure = TodoFailure::Offline;
                reply.text = "no connection to the store";
                return reply;
            }
            if (StringView(request.path) == kTodoLoginStartPath) {
                reply.status = _loginStartStatus;
                reply.body = _loginStartBody;
                return reply;
            }
            if (StringView(request.path) == kTodoLoginPollPath) {
                reply.status = 200;
                reply.body = R"({"status": "pending"})";
                if (!_loginPolls.empty()) {
                    reply.status = _loginPolls.front().first;
                    reply.body = std::move(_loginPolls.front().second);
                    _loginPolls.erase(_loginPolls.begin());
                }
                return reply;
            }
            if (request.method == TodoMethod::Post) {
                if (!_nextPosts.empty()) {
                    reply.status = _nextPosts.front().first;
                    reply.body = std::move(_nextPosts.front().second);
                    _nextPosts.erase(_nextPosts.begin());
                    return reply;
                }
                reply.status = _postStatus;
                reply.body = _postEchoes ? request.body : _postBody;
                return reply;
            }
            if (_getStatus != 0) {
                reply.status = _getStatus;
                reply.body = _getBody;
                return reply;
            }
            if (StringView(request.path).starts_with("/api/v1/areas")) {
                reply.status = 200;
                reply.body = _areas;
                return reply;
            }
            if (StringView(request.path).starts_with("/api/v1/tags")) {
                reply.status = _tagsStatus != 0 ? _tagsStatus : 200;
                reply.body = _tags;
                return reply;
            }
            if (StringView(request.path).starts_with("/api/v1/entries/") && StringView(request.path).ends_with("/events")) {
                reply.status = _eventsStatus != 0 ? _eventsStatus : 200;
                reply.body = _events;
                return reply;
            }
            reply.etag = CurrentEtag();
            if (request.etag == reply.etag) {
                reply.status = 304;
                return reply;
            }
            reply.status = 200;
            reply.body = _entries;
            return reply;
        }

        Vector<Seen> _seen;
        Vector<TodoReply> _replies;
        Vector<TodoRequest> _heldRequests;
        String _entries = "[]";
        String _areas = "[]";
        String _tags = "[]";
        String _events = "[]";
        String _postBody;
        String _loginStartBody = Format(R"({{"url": "{}", "code": "{}", "secret": "{}", "expiresIn": 600, "interval": 5}})", kTodoTestPage, kTodoTestCode, kTodoTestSecret);
        Vector<Pair<int, String>> _loginPolls;
        Vector<Pair<int, String>> _nextPosts;
        int _loginStartStatus = 200;
        String _getBody;
        int _postStatus = 201;
        int _getStatus = 0;
        int _tagsStatus = 0;
        int _eventsStatus = 0;
        int _revision = 1;
        int _cancels = 0;
        bool _postEchoes = true;
        bool _offline = false;
        bool _held = false;
        bool _answersAfterCancel = false;
    };

}  // namespace BECore::Tests
