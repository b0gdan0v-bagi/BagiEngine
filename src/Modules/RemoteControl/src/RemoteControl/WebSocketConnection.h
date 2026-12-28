#pragma once

#include <BECore/Memory/MemTag.h>
#include <BECore/Profiler/Profile.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/RefCounted/New.h>
#include <BECore/Threading/ConditionVariable.h>
#include <BECore/Threading/Mutex.h>
#include <BECore/Threading/Thread.h>
#include <BECore/Types/Fifo.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <RemoteControl/Socket.h>
#include <RemoteControl/WebSocketFrame.h>
#include <RemoteControl/WebSocketHandshake.h>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <utility>

namespace BECore {

    /// A connection of a WebSocketListener; numbered by the listener from 1, never reused while the listener lives
    using WebSocketConnectionId = uint64_t;

    /// What a connection takes from the listener that made it (copied, because a connection can outlive the listener's settings)
    struct WebSocketConnectionSettings {
        /// What the send queue may hold (frames are counted as at kQueuedFrameCostBytes). A frame that piles it over drops the
        /// connection; one that is over it alone is only refused (FitsSendQueue)
        size_t maxOutboxBytes = 1024 * 1024;

        /// How long a queued close frame may take to reach the client before the connection is cut
        std::chrono::milliseconds closeTimeout{10'000};

        /// The prefix of the log lines of this connection
        String logName = "WebSocket";

        /// The text of the 503 a client gets when AdmitClientFn refuses it
        String busyMessage = "the server has too many connections";

        /// Name and sort index of the writer thread in the profiler
        String writerThreadName = "WebSocket writer";
        uint32_t writerThreadOrder = 202;
    };

    /// Asked once per handshake of a server behind trusted proxies (HandshakePolicy::trustedProxyHops), after the request is accepted
    /// and before the 101, with the client address the proxies report. False: the client is answered with a 503 and no connection
    /// opens. It runs on the reader thread, and it has to call SetClientAddress() itself (so the check and the address are one step).
    /// Called only during Handshake(), so a view of the caller's lambda is enough.
    using AdmitClientFn = FunctionRef<bool(const String& clientAddress)>;

    /// How long a peer that got its last answer may take to stop sending and close
    inline constexpr std::chrono::milliseconds kAnswerDrainLimit{1000};

    /// Sends @p answer, the last the peer gets on @p socket, and reads what the peer still sends until it closes, so that the
    /// socket can be closed after: closing over unread data resets the connection, and a reset can destroy the answer on the
    /// other side. Blocks for at most kAnswerDrainLimit of draining; ShutdownBoth() from another thread ends it
    void SendFinalAnswer(Socket& socket, StringView answer);

    /**
     * @brief One encoded frame that many connections send: a broadcast encodes its text once and queues this on each recipient
     * (`WebSocketConnection::QueueShared`), instead of one copy of the bytes per connection.
     *
     * Immutable after construction, so the writer threads that read `bytes` need no lock; the last connection to finish with it frees
     * it. Atomic count: the holders are the writer threads of different connections.
     */
    class WebSocketSharedFrame : public RefCountedAtomic {
    public:
        /// An unmasked text frame holding @p text, encoded with one reserve and one copy
        [[nodiscard]] static IntrusivePtr<WebSocketSharedFrame> MakeText(StringView text);

        explicit WebSocketSharedFrame(Vector<uint8_t> frameBytes) : bytes(std::move(frameBytes)) {}

        const Vector<uint8_t> bytes;
    };

    /**
     * @brief One client of a WebSocketListener: its socket, the two threads that serve it and the queue of frames waiting to be sent.
     *
     * The reader thread is started and joined by the listener; it does the handshake, starts the writer and reads. The writer thread
     * sends from the queue, so a caller of the Queue functions (any thread) never blocks on the network, and a client that does not
     * read cannot stall anybody: when its queue piles up past the cap the connection is dropped. The Queue functions are safe from any
     * thread and after the connection ended (they take nothing then), so a holder of an IntrusivePtr may call them late.
     *
     * Atomic count: the listener, the reader thread, the handler's own tables and a reply that outlives the request each hold one,
     * and the last holder is whichever thread lets go last.
     */
    class WebSocketConnection : public RefCountedAtomic {
    public:
        /// What a queued frame counts against maxOutboxBytes beyond its own bytes: its place in the queue and its heap block, which
        /// for tiny frames are far more memory than the bytes. A pong counts nothing, because only one ever waits (QueuePong)
        static constexpr size_t kQueuedFrameCostBytes = 128;

        WebSocketConnection(WebSocketConnectionId id, Socket socket, String peerAddress, WebSocketConnectionSettings settings);

        WebSocketConnection(const WebSocketConnection&) = delete;
        WebSocketConnection& operator=(const WebSocketConnection&) = delete;

        [[nodiscard]] WebSocketConnectionId GetId() const {
            return _id;
        }

        /// The IPv4 address of the socket's peer as dotted text ("?" when it is unknown); a proxy's, for a server behind one
        [[nodiscard]] const String& GetPeerAddress() const {
            return _peerAddress;
        }

        /// The address of the client for the per-address rules: the peer address until the handshake of a server behind trusted
        /// proxies has set the one they report. Any thread
        [[nodiscard]] String GetClientAddress() const;

        /// True once SetClientAddress() was called: the handshake of a server behind trusted proxies has settled who the client is
        [[nodiscard]] bool HasClientAddress() const;

        /// Sets the address that GetClientAddress() returns (see AdmitClientFn); once, by the reader thread during the handshake
        void SetClientAddress(String address);

        /// How many bytes arrived from the client so far, the handshake included. Grows with every receive, so a caller that
        /// reads it twice learns whether the client sent anything in between (a pong counts)
        [[nodiscard]] uint64_t GetBytesReceived() const {
            return _bytesReceived.load(std::memory_order_relaxed);
        }

        /// True from the end of the handshake until the connection is closing or dropped
        [[nodiscard]] bool IsOpen() const;

        /// Whether a queued frame has not reached the socket yet; false for a dropped connection, which sends nothing more. Any thread
        [[nodiscard]] bool HasUnsentFrames() const;

        /// Reads what has arrived (reader thread only); counts it in GetBytesReceived()
        [[nodiscard]] std::expected<size_t, SocketError> Receive(Span<uint8_t> buffer);

        /// Reads the HTTP request, answers it and leaves in @p pendingBytes what came after it. With policy.trustedProxyHops > 0 the
        /// client address the proxies report is found first and passed to @p admit (when there is one; otherwise it is simply set).
        /// False: no WebSocket connection (the client was answered with an error or is gone)
        bool Handshake(const HandshakePolicy& policy, std::chrono::milliseconds timeout, Vector<uint8_t>& pendingBytes, Optional<AdmitClientFn> admit = std::nullopt);

        void StartReader(Thread reader) {
            _reader = std::move(reader);
        }

        /// Joins the reader thread; the reader joins the writer before it ends
        void Join() {
            if (_reader.joinable()) {
                _reader.join();
            }
        }

        void MarkFinished() {
            _finished = true;
        }

        [[nodiscard]] bool IsFinished() const {
            return _finished;
        }

        /// Opens the queue and starts the writer thread (reader thread, after the handshake)
        void StartWriter();

        /// Called by the reader when it is done: a queued close frame is sent, anything else is dropped; then the writer ends
        void EndReading();

        /// Whether a frame of @p payloadBytes can be queued at all, that is whether it is within maxOutboxBytes by itself. Any thread
        [[nodiscard]] bool FitsSendQueue(size_t payloadBytes) const {
            return GetQueuedCost(GetWebSocketFrameSize(payloadBytes)) <= _settings.maxOutboxBytes;
        }

        /// Queues a text frame; false when the connection takes no more frames, and for a text that does not fit (FitsSendQueue),
        /// which leaves the connection open
        bool QueueText(StringView text) {
            BE_MEM_TAG(Network);
            BE_PROFILE_SCOPE("WS encode");
            return QueueFrame(EncodeTextFrame(text), /*isClose=*/false);
        }

        bool QueuePing(Span<const uint8_t> payload = {}) {
            BE_MEM_TAG(Network);
            BE_PROFILE_SCOPE("WS encode");
            return QueueFrame(EncodeFrame(WebSocketOpcode::kPing, payload), /*isClose=*/false);
        }

        /// Queues a pong, false when the connection takes no more frames. While one waits, a further call only replaces its payload
        /// (RFC 6455, 5.5.3: the latest ping is the one to answer), so a client that pings and does not read cannot fill the queue
        bool QueuePong(Span<const uint8_t> payload);

        /// Queues the close frame; the connection ends after it was sent
        bool QueueClose(uint16_t code, StringView reason) {
            BE_MEM_TAG(Network);
            BE_PROFILE_SCOPE("WS encode");
            return QueueFrame(EncodeCloseFrame(code, reason), /*isClose=*/true);
        }

        /// Queues a frame that other connections send too, under the same rules as QueueText (it counts against maxOutboxBytes of this
        /// connection, and what piles up over the cap drops only this connection)
        bool QueueShared(const IntrusivePtr<WebSocketSharedFrame>& frame);

        /// Drops what is queued and ends both directions now; wakes the threads that wait on the socket or the queue
        void Abort();

        /// Abort() when a close frame was queued closeTimeout or more before @p now: a client that does not read it must not keep the threads and the slot
        void AbortIfCloseIsOverdue(std::chrono::steady_clock::time_point now);

    private:
        /// Exactly one of `own` (a frame made for this connection) and `shared` is set, except in the place of the waiting pong,
        /// whose bytes stay in `_pongFrame` until the writer reaches it
        struct OutgoingFrame {
            Vector<uint8_t> own;
            IntrusivePtr<WebSocketSharedFrame> shared;
            bool isClose = false;
            bool isPong = false;

            [[nodiscard]] Span<const uint8_t> Bytes() const {
                const Vector<uint8_t>& bytes = shared ? shared->bytes : own;
                return Span<const uint8_t>(bytes.data(), bytes.size());
            }
        };
        static_assert(sizeof(OutgoingFrame) < kQueuedFrameCostBytes, "the charge covers the place in the queue and leaves room for the heap block");

        /// What a frame of @p frameBytes counts against maxOutboxBytes
        [[nodiscard]] static constexpr size_t GetQueuedCost(size_t frameBytes) {
            return frameBytes + kQueuedFrameCostBytes;
        }

        bool QueueFrame(Vector<uint8_t> bytes, bool isClose);
        bool Enqueue(OutgoingFrame frame);
        void WriterLoop();

        const WebSocketConnectionId _id;
        const String _peerAddress;
        const WebSocketConnectionSettings _settings;

        Socket _socket;
        Thread _reader;  // started and joined by the listener (accept thread and Stop()), never touched by the connection's own threads
        Thread _writer;  // started and joined by the reader thread
        std::atomic<bool> _finished{false};
        std::atomic<uint64_t> _bytesReceived{0};
        std::atomic<bool> _closeSent{false};  // set by the writer: what arrives from now on is discarded

        mutable Mutex _mutex{BE_LOCK_SITE("WebSocket connection")};  // guards everything below
        ConditionVariable _wake;
        Fifo<OutgoingFrame> _outbox;
        size_t _outboxBytes = 0;
        Vector<uint8_t> _pongFrame;  // the encoded pong that waits; not empty exactly while _outbox holds its place
        bool _open = false;          // handshake done, the writer runs
        bool _closing = false;       // a close frame is queued: nothing may follow it
        bool _sending = false;       // the writer has a frame it took from the queue
        bool _aborted = false;
        Optional<std::chrono::steady_clock::time_point> _closeDeadline;
        String _clientAddress;  // empty: the peer address
    };

}  // namespace BECore
