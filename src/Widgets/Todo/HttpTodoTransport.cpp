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

    HttpTodoTransport::HttpTodoTransport(HttpClientSettings settings)
        : _settings(std::move(settings)),
          _worker(BE_LOCK_SITE("Todo transport"), kThreadName, kThreadOrder, [this](const TodoRequest& request, const std::atomic<bool>& cancel) { return Ask(request, cancel); }, &WakeMainLoop) {}

    HttpTodoTransport::~HttpTodoTransport() = default;

    void HttpTodoTransport::Start(TodoRequest request) {
        _worker.Start(std::move(request));
    }

    Optional<TodoReply> HttpTodoTransport::TakeReply() {
        return _worker.TakeReply();
    }

    void HttpTodoTransport::Cancel() {
        _worker.Cancel();
    }

    TodoReply HttpTodoTransport::Ask(const TodoRequest& request, const std::atomic<bool>& cancel) {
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

        auto answer = HttpClient::Send(*url, std::move(http), _settings, &cancel);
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
