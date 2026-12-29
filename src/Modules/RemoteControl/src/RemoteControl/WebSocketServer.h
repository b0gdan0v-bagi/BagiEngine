#pragma once

#include <BECore/Control/ControlClient.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Threading/LockSite.h>
#include <BECore/Threading/Mutex.h>
#include <RemoteControl/WebSocketListener.h>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>

namespace BECore {

    class ControlService;

    /**
     * @brief The WebSocket transport of the control API: a server on 127.0.0.1 that feeds ControlService::Post().
     *
     * A WebSocketListener (which owns the threads, the connections and the limits) plus the glue: every connection is a client of the
     * service (ControlClient), every text message of it is a request posted as that client; the response goes back to the connection that sent it, and the events of ControlService::Publish() go to
     * every open connection. See RemoteControl/CLAUDE.md for the protocol details and the limits.
     *
     * A client that does not read cannot stall the game: when its queue passes kMaxOutboxBytes the connection is dropped. The main
     * thread calls Start() and Stop(); responses are queued from the main thread, never sent from it.
     *
     * Stop() the server before ControlService::Shutdown().
     */
    class WebSocketServer {
    public:
        /// Open connections, handshakes included; the next client gets a 503
        static constexpr size_t kMaxConnections = 4;

        /// What a connection may hold in its send queue before it is dropped
        static constexpr size_t kMaxOutboxBytes = 16 * 1024 * 1024;

        /// How long a client has to complete the handshake after it connected
        static constexpr std::chrono::milliseconds kHandshakeTimeout = kDefaultHandshakeTimeout;

        explicit WebSocketServer(ControlService& service);
        ~WebSocketServer();

        WebSocketServer(const WebSocketServer&) = delete;
        WebSocketServer& operator=(const WebSocketServer&) = delete;

        /// Starts listening on 127.0.0.1:@p port (0 picks a free port) and returns the port in use. The error is a message for the log (a port that is taken, for example)
        [[nodiscard]] std::expected<uint16_t, ControlError> Start(uint16_t port);

        /// Closes the listener and every connection and joins the threads. Safe to call twice and when never started
        void Stop();

        /// Waits until the answers already given are on their sockets, at most @p limit: Stop() drops what is still queued. Main thread
        void Flush(std::chrono::milliseconds limit) {
            _listener.Flush(limit);
        }

        [[nodiscard]] bool IsRunning() const {
            return _listener.IsRunning();
        }

        /// The port in use; 0 when the server is not running
        [[nodiscard]] uint16_t GetPort() const {
            return _listener.GetPort();
        }

        /// Connections that finished the handshake and have not ended yet. Any thread
        [[nodiscard]] uint32_t GetClientCount() const {
            return _clientCount.load(std::memory_order_relaxed);
        }

    private:
        struct ConnectionClient {
            WebSocketConnectionId connection = 0;
            IntrusivePtr<ControlClient> client;
        };

        /// The handler of the listener; its functions run on the reader threads
        [[nodiscard]] WebSocketHandler MakeHandler();
        [[nodiscard]] IntrusivePtr<ControlClient> FindClient(WebSocketConnectionId connection);
        [[nodiscard]] IntrusivePtr<ControlClient> TakeClient(WebSocketConnectionId connection);

        // The members the handler uses are before _listener, which is built with it and calls it until it is destroyed
        ControlService& _service;
        std::atomic<uint32_t> _clientCount{0};
        Mutex _clientsMutex{BE_LOCK_SITE("Control connection clients")};
        Vector<ConnectionClient> _clients;  // one per open connection; guarded by _clientsMutex
        WebSocketListener _listener;
    };

}  // namespace BECore
