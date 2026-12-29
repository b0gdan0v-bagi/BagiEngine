#pragma once

#if BE_WITH_REMOTE_CONTROL

#include <BECore/Utils/RequestWorker.h>
#include <RemoteControl/HttpClient.h>
#include <Widgets/Todo/TodoTransport.h>
#include <atomic>

namespace BECore {

    /**
     * @brief The desktop's transport: HttpClient::Send() on a thread of its own, one request at a time.
     *
     * A RequestWorker, whose rules of a second Start() and of the reply apply: the caller takes a reply before it starts again. A reply is in
     * place before the main loop is woken (WakeMainLoop()). The destructor sets the cancel flag and joins, so it returns within
     * Socket::kWakeInterval of a request in flight (a name lookup in progress and a blocked write of the request are the waits it cannot end).
     */
    class HttpTodoTransport final : public ITodoTransport {
    public:
        explicit HttpTodoTransport(HttpClientSettings settings = {});
        ~HttpTodoTransport() override;

        HttpTodoTransport(const HttpTodoTransport&) = delete;
        HttpTodoTransport& operator=(const HttpTodoTransport&) = delete;

        void Start(TodoRequest request) override;
        [[nodiscard]] Optional<TodoReply> TakeReply() override;
        void Cancel() override;

    private:
        [[nodiscard]] TodoReply Ask(const TodoRequest& request, const std::atomic<bool>& cancel);

        HttpClientSettings _settings;
        /// Declared after what Ask() reads, so its thread is joined first
        RequestWorker<TodoRequest, TodoReply> _worker;
    };

}  // namespace BECore

#endif  // BE_WITH_REMOTE_CONTROL
