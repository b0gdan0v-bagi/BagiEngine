#pragma once

#include <BECore/Control/ControlTypes.h>
#include <BECore/Threading/ConditionVariable.h>
#include <BECore/Threading/LockGuards.h>
#include <BECore/Threading/Mutex.h>
#include <BECore/Threading/Thread.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <RemoteControl/HttpRequest.h>
#include <RemoteControl/HttpResponse.h>
#include <RemoteControl/Socket.h>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>

namespace BECore {

    /// The limits and names of one server
    struct HttpServerSettings {
        /// Connections served at once. As many more are told that the server is busy (503), any beyond that are closed
        size_t maxConnections = 8;

        /// One deadline for a whole request, from the accept to its last byte: a timeout per read would let a client that sends
        /// a byte now and then hold a connection for ever
        std::chrono::milliseconds requestTimeout{10'000};

        /// How long a client has to take its answer before the connection is cut
        std::chrono::milliseconds sendTimeout{10'000};

        /// How long Stop() waits for the answers under way to reach their clients
        std::chrono::milliseconds stopGrace{2'000};

        /// The prefix of the log lines
        String logName = "HTTP";

        /// The names of the threads in the profiler: `<threadName> accept` and `connection`, sorted from `threadOrder`
        String threadName = "HTTP";
        uint32_t threadOrder = 210;
    };

    /// What a server does with the requests its policy admits
    struct HttpServerHandler {
        /// Answers one request. It runs on the thread of the connection, so calls of different connections overlap, and it may
        /// block while another thread makes the answer, as long as wake() ends that wait
        MoveOnlyFunction<HttpResponse(const HttpRequest&)> answer;

        /**
         * Ends every wait of answer(), those that begin after the call too (a request may be on its way to answer() when the
         * call is made), until the server is started again. Stop() calls it before it joins anything: the thread that stops the
         * server is often the one a waiting answer() needs, so joining first would never return. May be empty when answer()
         * never waits. It must not call Stop()
         */
        MoveOnlyFunction<void()> wake;
    };

    /**
     * @brief A small HTTP/1.1 server on 127.0.0.1 for the tools and the browser of this machine: an accept thread, a bounded number of
     * connections, one request per connection, which is closed after its answer.
     *
     * A request is read by HttpRequestReader under the policy of the server, so handler.answer() only sees requests the policy
     * admits. The answer to a `HEAD` is its head alone, whatever body handler.answer() gave. Start() and Stop() belong to one
     * thread. It binds the loopback only.
     */
    class HttpServer {
    public:
        /// The policy and the handler are used by several threads at once
        HttpServer(HttpServerSettings settings, HttpLocalPolicy policy, HttpServerHandler handler);
        ~HttpServer();

        HttpServer(const HttpServer&) = delete;
        HttpServer& operator=(const HttpServer&) = delete;

        /// Starts listening on @p port of 127.0.0.1 (0 picks a free port) and returns the port in use. The error is a message for the log
        [[nodiscard]] std::expected<uint16_t, ControlError> Start(uint16_t port);

        /// Wakes the waiting handlers, closes the listener and every connection and joins the threads. A request that is read gets its answer
        /// first, within HttpServerSettings::stopGrace: the editor that ends itself has just answered the call that asked for it. No handler runs
        /// after it returns. Safe to call twice and when never started
        void Stop();

        [[nodiscard]] bool IsRunning() const {
            return _listener.IsValid();
        }

        /// The port in use; 0 when the server is not running
        [[nodiscard]] uint16_t GetPort() const {
            return _port;
        }

    private:
        struct Connection {
            Socket socket;
            Thread thread;
            /// Over the limit: the client gets the 503 and nothing of it is read as a request
            bool busy = false;
            /// When the accept thread cuts the connection; the latest time there is while no answer is being sent
            std::atomic<std::chrono::steady_clock::time_point> cutAt{std::chrono::steady_clock::time_point::max()};
            /// Its request is read: the handler has it, or its answer is on the way
            std::atomic<bool> answering{false};
            std::atomic<bool> finished{false};
        };

        void AcceptLoop();
        void AddConnection(Socket socket);
        void ReapAndCutConnections();
        void RunConnection(Connection& connection);
        void ServeRequest(Connection& connection);
        void SendResponse(Connection& connection, HttpResponse response, bool headOnly = false);

        const HttpServerSettings _settings;
        const HttpLocalPolicy _policy;
        const HttpServerHandler _handler;
        Socket _listener;
        uint16_t _port = 0;
        std::atomic<bool> _stopping{false};
        /// Stop() waits on it for the answers under way
        Mutex _finishedMutex{BE_LOCK_SITE("HTTP connections")};
        ConditionVariable _finishedChanged;
        Thread _acceptThread;
        /// The accept thread's own; Stop() takes it after it joined that thread, so it needs no lock
        Vector<UniquePtr<Connection>> _connections;
    };

}  // namespace BECore
