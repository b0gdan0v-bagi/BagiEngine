#pragma once

#if BE_WITH_REMOTE_CONTROL

#include <BECore/Threading/ConditionVariable.h>
#include <BECore/Threading/Mutex.h>
#include <BECore/Threading/Thread.h>
#include <RemoteControl/HttpClient.h>
#include <Widgets/Todo/TodoTransport.h>
#include <atomic>

namespace BECore {

    /**
     * @brief The desktop's transport: HttpClient::Send() on a thread of its own, one request at a time.
     *
     * The thread starts with the first request. A reply is in place before the main loop is woken (WakeMainLoop()). The destructor sets the
     * cancel flag and joins, so it returns within Socket::kWakeInterval of a request in flight (a name lookup in progress and a blocked write of
     * the request are the waits it cannot end). A Start() while a request runs waits for it; a second one replaces the one waiting. A reply not yet taken is replaced by the
     * next one, so the caller takes it before it starts again. The request, and with it the token, is gone from here once its answer is made.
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
        void WorkerMain();
        [[nodiscard]] TodoReply Ask(const TodoRequest& request);

        HttpClientSettings _settings;
        Mutex _mutex{BE_LOCK_SITE("Todo transport")};
        ConditionVariable _wake;
        Thread _worker;
        Optional<TodoRequest> _pending;
        Optional<TodoReply> _reply;
        bool _busy = false;
        bool _stop = false;
        /// Read by HttpClient::Send() on the worker; set under the mutex
        std::atomic<bool> _cancel{false};
    };

}  // namespace BECore

#endif  // BE_WITH_REMOTE_CONTROL
