#pragma once

#include <Common/Printers.h>
#include <Widgets/Todo/TodoTransport.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    /// The token every request of a test carries; the fake store checks it is in the token field and in no other
    inline constexpr StringView kTodoTestToken = "todo-test-token-4711";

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
        };

        void Start(TodoRequest request) override {
            Seen seen{request.method, request.address, request.path, request.body, request.etag, request.token.Reveal() == kTodoTestToken};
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

        /// What a `POST` is answered with
        void SetPostAnswer(int status, String body) {
            _postStatus = status;
            _postBody = std::move(body);
        }

        /// Every GET is answered with this status and body (an unauthorised answer, a failing store); 0 turns it off
        void SetGetStatus(int status, String body = {}) {
            _getStatus = status;
            _getBody = std::move(body);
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

        /// Every request carried the token in its token and nowhere else (the address, the path, the body, the `ETag`)
        void ExpectTokenOnlyWhereItBelongs() const {
            for (const Seen& seen : _seen) {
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
            if (request.method == TodoMethod::Post) {
                reply.status = _postStatus;
                reply.body = _postBody;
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
        String _postBody = "{}";
        String _getBody;
        int _postStatus = 201;
        int _getStatus = 0;
        int _tagsStatus = 0;
        int _eventsStatus = 0;
        int _revision = 1;
        int _cancels = 0;
        bool _offline = false;
        bool _held = false;
        bool _answersAfterCancel = false;
    };

}  // namespace BECore::Tests
