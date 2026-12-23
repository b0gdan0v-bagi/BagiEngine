#include "WebSocketListener.h"

#include <SDL3/SDL_timer.h>

namespace BECore {

    namespace {

        constexpr std::chrono::milliseconds kAcceptPollInterval{50};  // how soon Stop() is noticed by the accept thread
        constexpr uint32_t kFlushPollMs = 1;
        constexpr std::chrono::milliseconds kBusyDrainTimeout{100};  // how long a refused client gets to send its request before the 503
        constexpr size_t kMaxQueuedRefusals = 32;                    // more refused clients at once are closed without an answer
        constexpr size_t kReadChunkSize = 16 * 1024;
        constexpr int kServiceUnavailable = 503;

        /// Answers a client that cannot be served now. The request is read before the socket closes: closing with unread data makes the
        /// system reset the connection, and the client could lose the answer
        void RejectBusy(Socket socket, const String& message) {
            const String response = BuildRejectResponse(HandshakeError{kServiceUnavailable, message});
            (void)socket.SendAll(AsBytes(response));
            socket.SetReceiveTimeout(kBusyDrainTimeout);
            Array<uint8_t, kMaxHandshakeBytes> discarded;
            (void)socket.Receive(Span<uint8_t>(discarded.data(), discarded.size()));
        }

        [[nodiscard]] String MakeThreadName(const WebSocketListenerSettings& settings, StringView role) {
            return Format("{} {}", settings.threadName, role);
        }

    }  // namespace

    WebSocketListener::WebSocketListener(WebSocketListenerSettings settings, WebSocketHandler handler) : _settings(std::move(settings)), _handler(std::move(handler)) {}

    WebSocketListener::~WebSocketListener() {
        Stop();
    }

    std::expected<uint16_t, ControlError> WebSocketListener::Start(uint16_t port) {
        if (IsRunning()) {
            return std::unexpected(MakeControlError(RemoteControlErrors::kAlreadyRunning, "the server is already running"));
        }

        auto listener = Socket::Listen(port, _settings.bind);
        if (!listener) {
            const char* address = _settings.bind == SocketBind::Loopback ? "127.0.0.1" : "0.0.0.0";
            return std::unexpected(MakeControlError(RemoteControlErrors::kListenFailed, Format("cannot listen on {}:{}: {}", address, port, listener.error())));
        }
        _listener = std::move(*listener);
        _port = _listener.GetLocalPort();
        _stopping = false;

        _acceptThread = Thread(MakeThreadName(_settings, "accept").c_str(), _settings.threadOrder, [this] { AcceptLoop(); });
        _refusalThread = Thread(MakeThreadName(_settings, "refusal").c_str(), _settings.threadOrder, [this] { RefusalLoop(); });
        return _port;
    }

    void WebSocketListener::Stop() {
        if (!IsRunning()) {
            return;
        }

        {
            // The flag is part of the predicate of the refusal thread's wait
            LockGuard lock(_refusalsMutex);
            _stopping = true;
        }
        _refusalWake.notify_all();
        if (_acceptThread.joinable()) {
            _acceptThread.join();  // no connection is added after this
        }
        if (_refusalThread.joinable()) {
            _refusalThread.join();
        }
        _refusals.clear();
        _listener.Close();

        Vector<ConnectionPtr> connections;
        {
            LockGuard lock(_connectionsMutex);
            connections.swap(_connections);
        }
        for (const auto& connection : connections) {
            connection->Abort();
        }
        for (const auto& connection : connections) {
            connection->Join();
        }
        _port = 0;
    }

    void WebSocketListener::Flush(std::chrono::milliseconds limit) {
        const auto deadline = std::chrono::steady_clock::now() + limit;
        const auto hasUnsent = [this] {
            LockGuard lock(_connectionsMutex);
            return std::any_of(_connections.begin(), _connections.end(), [](const ConnectionPtr& connection) { return connection->HasUnsentFrames(); });
        };
        while (hasUnsent() && std::chrono::steady_clock::now() < deadline) {
            SDL_Delay(kFlushPollMs);
        }
    }

    void WebSocketListener::ForEachOpenConnection(FunctionRef<void(WebSocketConnection&)> visit) {
        // A local copy, not a member: the function may run on two threads and from inside a visit
        SmallVector<ConnectionPtr, kVisitInline> targets;
        {
            LockGuard lock(_connectionsMutex);
            targets.assign(_connections.begin(), _connections.end());
        }
        for (const auto& connection : targets) {
            if (connection->IsOpen()) {
                visit(*connection);
            }
        }
    }

    void WebSocketListener::BroadcastText(StringView text) {
        const IntrusivePtr<WebSocketSharedFrame> frame = WebSocketSharedFrame::MakeText(text);
        LockGuard lock(_connectionsMutex);
        for (const auto& connection : _connections) {
            // Refuses a connection that has not finished its handshake or is closing
            connection->QueueShared(frame);
        }
    }

    void WebSocketListener::AcceptLoop() {
        BE_MEM_TAG(Network);
        while (!_stopping) {
            String peerAddress;
            auto accepted = _listener.Accept(kAcceptPollInterval, &peerAddress);
            ReapFinishedConnections();
            CutOverdueCloses();
            if (accepted) {
                AddConnection(std::move(*accepted), std::move(peerAddress));
            } else if (accepted.error() == SocketError::Failed) {
                if (!_stopping) {
                    LOG_ERROR("{}: accepting connections failed, no new client can connect", _settings.logName);
                }
                return;
            }
        }
    }

    void WebSocketListener::CutOverdueCloses() {
        const auto now = std::chrono::steady_clock::now();
        LockGuard lock(_connectionsMutex);
        for (const auto& connection : _connections) {
            if (!connection->IsFinished()) {
                connection->AbortIfCloseIsOverdue(now);
            }
        }
    }

    void WebSocketListener::QueueRefusal(Socket socket) {
        {
            LockGuard lock(_refusalsMutex);
            if (_refusals.size() >= kMaxQueuedRefusals) {
                return;
            }
            _refusals.push_back(std::move(socket));
        }
        _refusalWake.notify_one();
    }

    void WebSocketListener::RefusalLoop() {
        BE_MEM_TAG(Network);
        for (;;) {
            Socket socket;
            {
                UniqueLock lock(_refusalsMutex);
                _refusalWake.wait(lock, [this] { return _stopping.load() || !_refusals.empty(); });
                if (_stopping) {
                    return;
                }
                socket = std::move(_refusals.front());
                _refusals.pop_front();
            }
            RejectBusy(std::move(socket), _settings.busyMessage);
        }
    }

    void WebSocketListener::AddConnection(Socket socket, String peerAddress) {
        bool perAddressLimit = false;
        {
            LockGuard lock(_connectionsMutex);
            size_t open = 0;
            size_t fromAddress = 0;
            for (const auto& other : _connections) {
                if (!other->IsFinished()) {
                    ++open;
                    fromAddress += other->GetPeerAddress() == peerAddress ? 1 : 0;
                }
            }
            // Behind trusted proxies every socket has a proxy's address: the limit is checked after the handshake, by the client's
            perAddressLimit = _settings.policy.trustedProxyHops == 0 && _settings.maxConnectionsPerAddress != 0 && fromAddress >= _settings.maxConnectionsPerAddress;
            if (open < _settings.maxConnections && !perAddressLimit) {
                WebSocketConnectionSettings connectionSettings;
                connectionSettings.maxOutboxBytes = _settings.maxOutboxBytes;
                connectionSettings.closeTimeout = _settings.closeTimeout;
                connectionSettings.logName = _settings.logName;
                connectionSettings.busyMessage = _settings.busyMessage;
                connectionSettings.writerThreadName = MakeThreadName(_settings, "writer");
                connectionSettings.writerThreadOrder = _settings.threadOrder + 2;

                auto connection = New<WebSocketConnection>(_nextId++, std::move(socket), std::move(peerAddress), std::move(connectionSettings));
                _connections.push_back(connection);
                connection->StartReader(Thread(MakeThreadName(_settings, "reader").c_str(), _settings.threadOrder + 1, [this, connection] { RunConnection(connection); }));
                return;
            }
        }
        if (perAddressLimit) {
            LOG_WARNING("{}: a client was refused, {} connections are open from {}", _settings.logName, _settings.maxConnectionsPerAddress, peerAddress);
        } else {
            LOG_WARNING("{}: a client was refused, {} connections are open", _settings.logName, _settings.maxConnections);
        }
        QueueRefusal(std::move(socket));
    }

    bool WebSocketListener::AdmitByClientAddress(WebSocketConnection& connection, const String& clientAddress) {
        // Counting the others and setting the address are one step under the lock, so two clients of one address that shake hands at
        // the same moment cannot both pass a limit of one. A connection that has not been admitted yet (still shaking hands, or just
        // refused) has no client address and counts for nobody
        LockGuard lock(_connectionsMutex);
        size_t fromAddress = 0;
        for (const auto& other : _connections) {
            if (other.Get() != &connection && !other->IsFinished() && other->HasClientAddress() && other->GetClientAddress() == clientAddress) {
                ++fromAddress;
            }
        }
        if (_settings.maxConnectionsPerAddress != 0 && fromAddress >= _settings.maxConnectionsPerAddress) {
            LOG_WARNING("{}: a client was refused, {} connections are open from {}", _settings.logName, _settings.maxConnectionsPerAddress, clientAddress);
            return false;
        }
        connection.SetClientAddress(clientAddress);
        return true;
    }

    void WebSocketListener::ReapFinishedConnections() {
        Vector<ConnectionPtr> finished;
        {
            LockGuard lock(_connectionsMutex);
            for (auto it = _connections.begin(); it != _connections.end();) {
                if ((*it)->IsFinished()) {
                    finished.push_back(*it);
                    it = _connections.erase(it);
                } else {
                    ++it;
                }
            }
        }
        for (const auto& connection : finished) {
            connection->Join();
        }
    }

    void WebSocketListener::RunConnection(const ConnectionPtr& connection) {
        BE_MEM_TAG(Network);
        Vector<uint8_t> pendingBytes;
        const auto admitByAddress = [this, &connection](const String& clientAddress) { return AdmitByClientAddress(*connection, clientAddress); };
        Optional<AdmitClientFn> admit;
        if (_settings.policy.trustedProxyHops != 0) {
            admit.emplace(admitByAddress);
        }
        if (connection->Handshake(_settings.policy, _settings.handshakeTimeout, pendingBytes, admit)) {
            LOG_INFO("{}: a client connected", _settings.logName);
            connection->StartWriter();
            if (_handler.onOpen) {
                _handler.onOpen(connection);
            }
            ReadMessages(connection, std::move(pendingBytes));
            connection->EndReading();
            LOG_INFO("{}: a client disconnected", _settings.logName);
            if (_handler.onClosed) {
                _handler.onClosed(connection);
            }
        } else {
            connection->EndReading();
        }
        connection->MarkFinished();
    }

    void WebSocketListener::ReadMessages(const ConnectionPtr& connection, Vector<uint8_t> pendingBytes) {
        WebSocketFrameParser parser(_settings.maxMessageBytes);
        // The zone ends before the handler runs, so the parse is not counted with the dispatch; the blocking Receive is outside both
        const auto feed = [&parser](Span<const uint8_t> bytes) {
            BE_PROFILE_SCOPE("WS read");
            parser.Feed(bytes);
        };
        const auto pop = [&parser] {
            BE_PROFILE_SCOPE("WS read");
            return parser.PopView();
        };
        feed(Span<const uint8_t>(pendingBytes.data(), pendingBytes.size()));

        Array<uint8_t, kReadChunkSize> chunk;
        for (;;) {
            for (;;) {
                auto popped = pop();
                if (!popped) {
                    LOG_WARNING("{}: a client broke the protocol: {}", _settings.logName, popped.error().reason);
                    connection->QueueClose(popped.error().closeCode, popped.error().reason);
                    return;
                }
                if (!popped->has_value()) {
                    break;
                }
                if (!HandleMessage(connection, **popped)) {
                    return;
                }
            }

            const auto received = connection->Receive(Span<uint8_t>(chunk.data(), chunk.size()));
            if (!received) {
                return;
            }
            feed(Span<const uint8_t>(chunk.data(), *received));
        }
    }

    bool WebSocketListener::HandleMessage(const ConnectionPtr& connection, WebSocketMessageView message) {
        BE_PROFILE_SCOPE("WS dispatch");
        switch (message.kind) {
            case WebSocketMessageKind::Text:
                return _handler.onMessage ? _handler.onMessage(connection, message) : true;
            case WebSocketMessageKind::Binary:
                connection->QueueClose(WebSocketCloseCode::kUnsupportedData, "binary messages are not supported");
                return false;
            case WebSocketMessageKind::Ping:
                connection->QueuePong(message.payload);
                return true;
            case WebSocketMessageKind::Pong:
                return true;
            case WebSocketMessageKind::Close:
                connection->QueueClose(message.closeCode == WebSocketCloseCode::kNoStatusReceived ? WebSocketCloseCode::kNormal : message.closeCode, {});
                return false;
        }
        return false;
    }

}  // namespace BECore
