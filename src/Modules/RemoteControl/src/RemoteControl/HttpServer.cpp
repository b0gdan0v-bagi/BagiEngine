#include "HttpServer.h"

#include <BECore/Memory/MemTag.h>
#include <RemoteControl/WebSocketListener.h>

namespace BECore {

    namespace {

        constexpr std::chrono::milliseconds kAcceptPollInterval{50};  // how soon Stop() and a deadline of a send are noticed
        /// How long a client gets to close after its answer, so that what it still sends does not reset the connection (Socket::FinishSending)
        constexpr std::chrono::milliseconds kDrainLimit{1000};
        constexpr size_t kReadChunkSize = 16 * 1024;
        /// How much of a file is in memory at a time, the head of its answer included
        constexpr size_t kFilePieceSize = 64 * 1024;
        constexpr StringView kHeadMethod = "HEAD";

        /// Sends @p head and then @p body in pieces; false when the connection or the file ends before the announced size. The
        /// head goes with the first piece: a small write of its own would hold the next one back for the client's acknowledgement
        bool SendWithFile(Socket& socket, StringView head, HttpFileBody& body, StringView logName) {
            Vector<uint8_t> piece(std::max(kFilePieceSize, head.size()));
            std::copy(head.begin(), head.end(), piece.begin());
            size_t filled = head.size();
            uint64_t left = body.size;
            do {
                const auto wanted = static_cast<size_t>(std::min<uint64_t>(left, piece.size() - filled));
                const auto read = body.file.Read(piece.data() + filled, wanted);
                if (!read || *read != wanted) {
                    LOG_WARNING("{}: a file could not be read whole, its answer is cut: {}", logName, read ? StringView("it got shorter") : StringView(read.error()));
                    return false;
                }
                left -= wanted;
                if (!socket.SendAll(Span<const uint8_t>(piece.data(), filled + wanted))) {
                    return false;
                }
                filled = 0;
            } while (left != 0);
            return true;
        }

    }  // namespace

    HttpServer::HttpServer(HttpServerSettings settings, HttpLocalPolicy policy, HttpServerHandler handler) : _settings(std::move(settings)), _policy(std::move(policy)), _handler(std::move(handler)) {}

    HttpServer::~HttpServer() {
        Stop();
    }

    std::expected<uint16_t, ControlError> HttpServer::Start(uint16_t port) {
        if (IsRunning()) {
            return std::unexpected(MakeControlError(RemoteControlErrors::kAlreadyRunning, "the server is already running"));
        }

        auto listener = Socket::Listen(port, SocketBind::Loopback);
        if (!listener) {
            return std::unexpected(MakeControlError(RemoteControlErrors::kListenFailed, Format("cannot listen on 127.0.0.1:{}: {}", port, listener.error())));
        }
        _listener = std::move(*listener);
        _port = _listener.GetLocalPort();
        _stopping = false;

        _acceptThread = Thread(Format("{} accept", _settings.threadName).c_str(), _settings.threadOrder, [this] { AcceptLoop(); });
        return _port;
    }

    void HttpServer::Stop() {
        if (!IsRunning()) {
            return;
        }

        _stopping = true;
        // Before any join: a handler may wait for what this thread would give it
        if (_handler.wake) {
            _handler.wake();
        }
        if (_acceptThread.joinable()) {
            _acceptThread.join();  // no connection is added after this
        }
        _listener.Close();

        for (const auto& connection : _connections) {
            if (!connection->answering) {
                connection->socket.ShutdownBoth();  // what has not sent its request yet gets no answer
            }
        }
        {
            UniqueLock<Mutex> lock(_finishedMutex);
            _finishedChanged.wait_for(lock, _settings.stopGrace,
                                      [this] { return std::all_of(_connections.begin(), _connections.end(), [](const auto& connection) { return !connection->answering || connection->finished; }); });
        }
        for (const auto& connection : _connections) {
            connection->socket.ShutdownBoth();
        }
        for (const auto& connection : _connections) {
            connection->thread.join();
        }
        _connections.clear();
        _port = 0;
    }

    void HttpServer::AcceptLoop() {
        BE_MEM_TAG(Network);
        while (!_stopping) {
            auto accepted = _listener.Accept(kAcceptPollInterval);
            ReapAndCutConnections();
            if (accepted) {
                AddConnection(std::move(*accepted));
            } else if (accepted.error() == SocketError::Failed) {
                if (!_stopping) {
                    LOG_ERROR("{}: accepting connections failed, no new client can connect", _settings.logName);
                }
                return;
            }
        }
    }

    void HttpServer::AddConnection(Socket socket) {
        size_t served = 0;
        size_t busy = 0;
        for (const auto& connection : _connections) {
            (connection->busy ? busy : served) += 1;
        }
        const bool full = served >= _settings.maxConnections;
        if (full && busy >= _settings.maxConnections) {
            return;  // the socket closes without an answer: a thread for every client would be no limit
        }

        auto connection = MakeUnique<Connection>();
        connection->socket = std::move(socket);
        connection->busy = full;
        Connection& added = *connection;
        _connections.push_back(std::move(connection));
        added.thread = Thread(Format("{} connection", _settings.threadName).c_str(), _settings.threadOrder + 1, [this, &added] { RunConnection(added); });
    }

    void HttpServer::ReapAndCutConnections() {
        const auto now = std::chrono::steady_clock::now();
        for (auto it = _connections.begin(); it != _connections.end();) {
            Connection& connection = **it;
            if (connection.finished) {
                connection.thread.join();
                it = _connections.erase(it);
                continue;
            }
            if (now >= connection.cutAt.load()) {
                connection.socket.ShutdownBoth();
            }
            ++it;
        }
    }

    void HttpServer::RunConnection(Connection& connection) {
        BE_MEM_TAG(Network);
        if (connection.busy) {
            LOG_WARNING("{}: a client was refused, {} connections are open", _settings.logName, _settings.maxConnections);
            SendResponse(connection, MakeErrorResponse({HttpStatus::kServiceUnavailable, "the server has too many connections"}));
        } else {
            ServeRequest(connection);
        }
        {
            const LockGuard lock(_finishedMutex);
            connection.finished = true;
        }
        _finishedChanged.notify_all();
    }

    void HttpServer::ServeRequest(Connection& connection) {
        Socket& socket = connection.socket;
        HttpRequestReader reader(_policy);
        const auto deadline = std::chrono::steady_clock::now() + _settings.requestTimeout;
        Array<uint8_t, kReadChunkSize> chunk;
        while (reader.GetState() == HttpReadState::NeedMore) {
            // Zero would mean "wait for ever" to the socket, so a deadline that is (nearly) reached ends the read
            const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now());
            if (left <= std::chrono::milliseconds::zero()) {
                SendResponse(connection, MakeErrorResponse({HttpStatus::kRequestTimeout, "the request did not arrive in time"}));
                return;
            }
            socket.SetReceiveTimeout(left);
            const auto received = socket.Receive(Span<uint8_t>(chunk.data(), chunk.size()));
            if (received) {
                reader.Feed(Span<const uint8_t>(chunk.data(), *received));
            } else if (received.error() != SocketError::TimedOut) {
                return;  // the client left, or Stop() shut the socket down
            }
        }

        if (reader.GetState() == HttpReadState::Refused) {
            const HttpError& error = reader.GetError();
            // An MCP client opens with a GET that asks for an event stream, and the 405 is how it learns there is none
            if (error.status == HttpStatus::kMethodNotAllowed) {
                LOG_INFO("{}: a request was refused with {}: {}", _settings.logName, error.status, error.message);
            } else {
                LOG_WARNING("{}: a request was refused with {}: {}", _settings.logName, error.status, error.message);
            }
            SendResponse(connection, MakeErrorResponse(error));
            return;
        }
        // Set before _stopping is read: Stop() sets its flag and then reads this one, so one of the two sees the other
        connection.answering = true;
        if (_stopping) {
            return;
        }
        const bool headOnly = StringView(reader.GetRequest().method) == kHeadMethod;
        SendResponse(connection, _handler.answer(reader.GetRequest()), headOnly);
    }

    void HttpServer::SendResponse(Connection& connection, HttpResponse response, bool headOnly) {
        connection.cutAt = std::chrono::steady_clock::now() + _settings.sendTimeout;
        bool sent = false;
        if (headOnly) {
            sent = connection.socket.SendAll(AsBytes(BuildHttpResponseHead(response)));
        } else if (response.file) {
            sent = SendWithFile(connection.socket, BuildHttpResponseHead(response), *response.file, _settings.logName);
        } else {
            sent = connection.socket.SendAll(AsBytes(BuildHttpResponse(response)));
        }
        if (sent) {
            connection.socket.FinishSending(kDrainLimit);
        }
    }

}  // namespace BECore
