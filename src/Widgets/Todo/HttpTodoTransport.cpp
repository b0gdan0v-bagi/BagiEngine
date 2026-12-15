#include "HttpTodoTransport.h"

#if BE_WITH_REMOTE_CONTROL

#include <BECore/Time/FrameWake.h>

namespace BECore {

    namespace {

        constexpr const char* kThreadName = "Todo store";
        constexpr uint32_t kThreadOrder = 240;  // after the network threads of RemoteControl and Rooms (200 to 231)

        constexpr StringView kAccept = "Accept";
        constexpr StringView kContentType = "Content-Type";
        constexpr StringView kIfNoneMatch = "If-None-Match";
        constexpr StringView kJson = "application/json";

        TodoFailure ToFailure(HttpClientErrorKind kind) {
            switch (kind) {
                case HttpClientErrorKind::Connect:
                case HttpClientErrorKind::Tls:
                case HttpClientErrorKind::Timeout:
                    return TodoFailure::Offline;
                case HttpClientErrorKind::Cancelled:
                    return TodoFailure::Cancelled;
                case HttpClientErrorKind::Url:
                case HttpClientErrorKind::Protocol:
                case HttpClientErrorKind::TooLarge:
                    break;
            }
            return TodoFailure::Protocol;
        }

    }  // namespace

    HttpTodoTransport::HttpTodoTransport(HttpClientSettings settings) : _settings(std::move(settings)) {}

    HttpTodoTransport::~HttpTodoTransport() {
        {
            LockGuard lock(_mutex);
            _stop = true;
            _pending.reset();
            _cancel.store(true);
        }
        _wake.notify_all();
        if (_worker.joinable()) {
            _worker.join();
        }
    }

    void HttpTodoTransport::Start(TodoRequest request) {
        if (!_worker.joinable()) {
            _worker = Thread(kThreadName, kThreadOrder, [this] { WorkerMain(); });
        }
        {
            LockGuard lock(_mutex);
            _pending = std::move(request);
        }
        _wake.notify_one();
    }

    Optional<TodoReply> HttpTodoTransport::TakeReply() {
        LockGuard lock(_mutex);
        Optional<TodoReply> reply = std::move(_reply);
        _reply.reset();
        return reply;
    }

    void HttpTodoTransport::Cancel() {
        LockGuard lock(_mutex);
        _pending.reset();
        if (_busy) {
            _cancel.store(true);
        }
    }

    void HttpTodoTransport::WorkerMain() {
        UniqueLock lock(_mutex);
        while (true) {
            _wake.wait(lock, [this] { return _stop || _pending.has_value(); });
            if (_stop) {
                return;
            }
            // The request lives in this scope only: its token is gone with it
            {
                TodoRequest request = std::move(*_pending);
                _pending.reset();
                _busy = true;
                _cancel.store(false);
                lock.unlock();
                TodoReply reply = Ask(request);
                lock.lock();
                _busy = false;
                _reply = std::move(reply);
            }
            lock.unlock();
            WakeMainLoop();
            lock.lock();
        }
    }

    TodoReply HttpTodoTransport::Ask(const TodoRequest& request) {
        TodoReply reply;
        reply.tag = request.tag;

        const auto url = ParseHttpUrl(Format("{}{}", request.address, request.path));
        if (!url) {
            reply.failure = TodoFailure::Protocol;
            reply.text = Format("the address of the store is not usable: {}", url.error());
            return reply;
        }
        HttpClientRequest http;
        http.method = request.method == TodoMethod::Post ? "POST" : "GET";
        http.bearerToken = request.token.Reveal();
        http.headers.push_back({String(kAccept), String(kJson)});
        if (request.method == TodoMethod::Post) {
            http.headers.push_back({String(kContentType), String(kJson)});
            http.body = request.body;
        } else if (!request.etag.empty()) {
            http.headers.push_back({String(kIfNoneMatch), request.etag});
        }

        auto answer = HttpClient::Send(*url, std::move(http), _settings, &_cancel);
        if (!answer) {
            reply.failure = ToFailure(answer.error().kind);
            reply.text = std::move(answer.error().text);
            return reply;
        }
        reply.status = answer->status;
        reply.etag = std::move(answer->etag);
        reply.body = std::move(answer->body);
        return reply;
    }

}  // namespace BECore

#endif  // BE_WITH_REMOTE_CONTROL
