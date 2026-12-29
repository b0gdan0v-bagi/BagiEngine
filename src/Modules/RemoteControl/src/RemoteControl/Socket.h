#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/FunctionRef.h>
#include <BECore/Utils/StringUtils.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>

namespace BECore {

    /// Why a socket call did not give what it was asked for
    CORE_ENUM(SocketError, uint8_t, Closed, TimedOut, Failed)

    /// Which local addresses a listening socket accepts connections on
    CORE_ENUM(SocketBind, uint8_t, Loopback, AnyAddress)

    /// The bytes of @p text, for SendAll()
    [[nodiscard]] inline Span<const uint8_t> AsBytes(StringView text) {
        return StringUtils::AsBytes(text);
    }

    /// What is left until @p deadline, rounded up, so it is zero only once the deadline has passed. A wait with a socket's
    /// receive timeout has to end then: a timeout of zero waits for ever
    [[nodiscard]] inline std::chrono::milliseconds TimeLeftUntil(std::chrono::steady_clock::time_point deadline) {
        return std::max(std::chrono::ceil<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now()), std::chrono::milliseconds::zero());
    }

    namespace Detail {

        /// Whether the system error of a failed accept() (errno, WSAGetLastError() on Windows) says that the listening
        /// socket cannot be used any more; every other one passes, and Accept() waits it out
        [[nodiscard]] bool IsBrokenListenerError(int error);

        /// Whether @p host, an IPv4 address in host byte order, is one of the loopback block 127.0.0.0/8
        [[nodiscard]] bool IsLoopbackIPv4(uint32_t host);

    }  // namespace Detail

    /**
     * @brief A TCP socket (IPv4), POSIX or Winsock behind one interface.
     *
     * Owns its handle and closes it on destruction; move-only. A program the process starts does not get the handle, so it
     * cannot keep a port taken.
     *
     * On POSIX the calls block, so a thread that waits in Accept() or Receive() is woken by ShutdownBoth() from another
     * thread (a connected socket) or by its timeout (a listening socket, see Accept()). A listening socket binds the loopback (the control API is a local tool) or,
     * for a public server, every address (SocketBind); only IPv4 is supported. Connect() reaches any IPv4 host.
     *
     * Winsock does not wake a blocked recv() or send() on shutdown(), so there a connected socket is non-blocking
     * and Receive() / SendAll() wait in slices of kWakeInterval that look for ShutdownBoth(); the interface is the same.
     */
    class Socket {
    public:
        /// How often a waiting Receive() or SendAll() looks for ShutdownBoth() where the system does not wake it (Windows)
        static constexpr std::chrono::milliseconds kWakeInterval{50};

        Socket() = default;
        ~Socket();

        Socket(const Socket&) = delete;
        Socket& operator=(const Socket&) = delete;
        Socket(Socket&& other) noexcept;
        Socket& operator=(Socket&& other) noexcept;

        /// Listens on @p port, on 127.0.0.1 only or on every address (@p scope); port 0 lets the system pick a free one
        /// (GetLocalPort() tells which). The error is a message for the log and names the address used.
        /// On Windows a loopback listener queues as many connections as a public one, for the reason given at Connect()
        [[nodiscard]] static std::expected<Socket, String> Listen(uint16_t port, SocketBind scope = SocketBind::Loopback);

        /// Connects to 127.0.0.1:@p port (a loopback client of tests and tools); see the overload below
        [[nodiscard]] static std::expected<Socket, String> Connect(uint16_t port);

        /// Connects to @p host (a name or an IPv4 literal) and @p port. The name is resolved by the system (blocking, not
        /// bounded by @p timeout); the connection itself waits in slices of kWakeInterval, so an error "cancelled" follows
        /// within one slice after @p cancel (read from this thread, set from another) became true, and "timed out" after
        /// @p timeout. The error is a message for the log and names host:port.
        /// On Windows a connect to a loopback address (127.0.0.0/8) sends no SYN again: a closed port is refused at once,
        /// and so is a listener whose backlog is full. Other addresses keep the system's retries
        [[nodiscard]] static std::expected<Socket, String> Connect(StringView host, uint16_t port, std::chrono::milliseconds timeout, const std::atomic<bool>* cancel = nullptr);

        /// Waits up to @p timeout for a connection: TimedOut when none came, Failed only when the socket is broken or was shut down.
        /// What may pass (no free descriptor or buffer, a client gone before it was taken) is logged now and then, tried again
        /// while the timeout lasts and answered with TimedOut, so a caller that polls goes on.
        /// @p peerAddress, when given, gets the IPv4 address of the client as dotted text ("?" when it is unknown)
        [[nodiscard]] std::expected<Socket, SocketError> Accept(std::chrono::milliseconds timeout, String* peerAddress = nullptr);

        /// Sends all of @p data; false when the connection is gone
        [[nodiscard]] bool SendAll(Span<const uint8_t> data);

        /// One send that never waits, for a last word that is not worth a wait: true only when the system took all of
        /// @p data at once; with false a part of it may have gone. Never beside a SendAll() on the same socket
        [[nodiscard]] bool TrySend(Span<const uint8_t> data);

        /// Reads what has arrived, at most @p buffer.size() bytes (always at least one). Closed: the peer closed the connection or ShutdownBoth() was called
        [[nodiscard]] std::expected<size_t, SocketError> Receive(Span<uint8_t> buffer);

        /// Receive() gives up with TimedOut after @p timeout; zero waits for ever
        bool SetReceiveTimeout(std::chrono::milliseconds timeout);

        /// Ends the connection in both directions and wakes the threads blocked in Receive() or SendAll() on it (on Windows within kWakeInterval)
        void ShutdownBoth();

        /// Ends the sending direction, then reads and drops what the peer still sends until it closes, ShutdownBoth() is called or
        /// @p limit ran out. Closing a socket with unread data resets the connection, and a reset destroys what the peer has not read yet
        void FinishSending(std::chrono::milliseconds limit);

        void Close();

        [[nodiscard]] bool IsValid() const {
            return _handle != kInvalidHandle;
        }

        /// The port this socket is bound to or connected from; 0 when it is not valid
        [[nodiscard]] uint16_t GetLocalPort() const;

    private:
        static constexpr intptr_t kInvalidHandle = -1;

        explicit Socket(intptr_t handle) : _handle(handle) {}

        intptr_t _handle = kInvalidHandle;
        std::chrono::milliseconds _receiveTimeout = std::chrono::milliseconds::zero();  // zero: wait for ever
        std::atomic<bool> _shutDown{false};                                             // set by ShutdownBoth() from any thread, read by the thread that waits
        std::chrono::steady_clock::time_point _nextAcceptWarning{};                     // of the accepting thread alone
    };

    /**
     * @brief The loop of an accept thread: takes the connections of @p listener until @p stopping is set or the listener
     * breaks, which is logged under @p logName.
     *
     * @p onTick runs after every wait, whether a connection came or not; a wait is short, so what it watches and a set
     * @p stopping are noticed soon. @p onAccepted gets each connection with the peer's address (Socket::Accept()).
     */
    void RunAcceptLoop(Socket& listener, const std::atomic<bool>& stopping, StringView logName, FunctionRef<void()> onTick, FunctionRef<void(Socket, String)> onAccepted);

}  // namespace BECore
