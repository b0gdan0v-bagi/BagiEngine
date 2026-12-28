#pragma once

#include <BECore/Control/ControlTypes.h>
#include <BECore/Threading/ConditionVariable.h>
#include <BECore/Threading/Mutex.h>
#include <BECore/Threading/Thread.h>
#include <BECore/Types/Fifo.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <RemoteControl/WebSocketListener.h>
#include <RoomServer/RoomServerSettings.h>
#include <Rooms/RoomHub.h>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>

namespace BECore {

    class SeatedGameRegistry;

    /// What happened to a connection, as the hub thread reads it from the event queue
    CORE_ENUM(RoomServerEventKind, uint8_t, Opened, Message, Closed)

    /// What the periodic `Room server: <n> connections, <m> rooms` line says: the hub's own counts
    struct RoomServerStats {
        size_t connections = 0;
        size_t rooms = 0;

        [[nodiscard]] bool operator==(const RoomServerStats&) const = default;
    };

    /// Whether the hub thread logs the stats line now: the numbers differ from the ones last logged, and @p interval has passed since that line (or since the start).
    /// A zero or negative @p interval is off
    [[nodiscard]] bool ShouldLogRoomServerStats(const RoomServerStats& current, const RoomServerStats& lastLogged, RoomTime now, RoomTime lastLoggedAt, std::chrono::milliseconds interval);

    /// The close code the client gets when the hub ends its connection with @p reason (`RoomCloseReasons`); the table is in RoomServer/CLAUDE.md, "Close codes".
    /// Public so that an in-memory test world closes its links exactly as the wire does
    [[nodiscard]] uint16_t GetRoomCloseCode(StringView reason);

    /**
     * @brief The Rooms hub on the network: a WebSocket server whose every text message is a message of the room protocol.
     *
     * A WebSocketListener (RemoteControl) owns the sockets and the reader and writer threads of the connections. The hub (RoomHub)
     * is single-threaded, so **one hub thread** owns it: the reader threads push what happens (a connection opened, a text, a
     * connection closed) into a bounded queue, the hub thread drains it, feeds the hub in order and ticks it every `tickInterval`.
     * What the hub sends goes through the HubSink: `send` looks the connection up by its id and queues a text frame (it never
     * writes to a socket, so a slow client cannot stall the hub), `broadcast` encodes one text into one shared frame and queues it on
     * every recipient, `close` queues a close frame. For one connection the order of
     * the frames is the order the hub produced them.
     *
     * Records: with a `store` and a ticket secret a RoomStoreWorker runs what the hub asks of the storage on a third thread. Its results wake
     * the hub thread, which hands them to the hub; they wait in the worker, so a full queue of the readers does not hold them.
     *
     * Liveness: on every tick the hub thread looks at the byte counter of each open connection. One that sent nothing for
     * `pingInterval` gets a ping, one that sent nothing (a pong counts) for twice that is dropped, which the hub learns as a
     * disconnect.
     *
     * The queue holds at most kMaxQueuedEvents events and kMaxQueuedBytes of text: a reader that finds it full waits, so TCP slows
     * the fast sender and the memory stays bounded.
     *
     * Stop() with `shutdownGrace` first tells every client (close 1001 `server_stopping`) and waits, on the real clock, until the connections
     * have ended or the grace has passed; the hub thread runs meanwhile. Once the hub thread has ended, the record writes that wait get the
     * drain time of `storeWorker`.
     *
     * Start() and Stop() belong to one thread. See RoomServer/CLAUDE.md for the limits and the close codes.
     */
    class RoomWebSocketServer {
    public:
        static constexpr size_t kMaxQueuedEvents = 4096;
        static constexpr size_t kMaxQueuedBytes = 4 * 1024 * 1024;

        /// @param registry Must outlive the server; rooms create their games through it. Not changed while the server runs
        RoomWebSocketServer(const SeatedGameRegistry& registry, RoomServerSettings settings);
        ~RoomWebSocketServer();

        RoomWebSocketServer(const RoomWebSocketServer&) = delete;
        RoomWebSocketServer& operator=(const RoomWebSocketServer&) = delete;

        /// Starts listening on `settings.port` and runs the hub thread; returns the port in use. The error code is `listen_failed` (a port that is taken, for example)
        [[nodiscard]] std::expected<uint16_t, ControlError> Start();

        /// Ends every connection (after `shutdownGrace`, if any, for the clients to take the close 1001), joins every thread. Safe to call twice and when never started. After it returns no callback
        /// runs and nothing is sent
        void Stop();

        [[nodiscard]] bool IsRunning() const {
            return _listener.IsRunning();
        }

        /// The port in use; 0 when the server is not running
        [[nodiscard]] uint16_t GetPort() const {
            return _listener.GetPort();
        }

    private:
        struct Event {
            RoomServerEventKind kind = RoomServerEventKind::Opened;
            ConnectionId connection = 0;
            /// The text of a message; for `Opened` the client's address (empty when the hub is not to apply per-address rules), so the queue's
            /// byte count covers it
            String text;
        };

        /// Puts an event in the queue (the reader thread of a connection); waits while the queue is full. False when the server is stopping
        bool PushEvent(RoomServerEventKind kind, ConnectionId connection, String text);

        /// What the hub thread knows about the life of one connection
        struct Liveness {
            uint64_t bytesReceived = 0;  // the counter when it last changed
            RoomTime lastLife;           // when anything last arrived
            bool pingSent = false;       // a ping went out since then
        };
        using LivenessMap = HashMap<ConnectionId, Liveness>;

        [[nodiscard]] WebSocketHandler MakeHandler();
        void RunHub();

        /// The store worker has results: wakes the hub thread (called from the worker's thread, and from the hub's own when it refuses a request)
        void WakeForRecords();

        /// Gives the hub what the store worker has ready (hub thread). @p results is the thread's scratch list
        void TakeRecordResults(RoomHub& hub, Vector<RoomRecordResult>& results);

        /// The first part of Stop() with a grace: queues close 1001 `server_stopping` on every open connection (and, through `_draining`, on one that opens meanwhile)
        /// and waits until all have ended or `shutdownGrace` has passed
        void DrainConnections();

        /// Logs the stats line when ShouldLogRoomServerStats() says so (hub thread, on the tick)
        void LogStats(const RoomHub& hub, RoomServerStats& lastLogged, RoomTime& lastLoggedAt, RoomTime now) const;

        /// Pings the connections that went quiet and drops the ones that did not answer (hub thread, on the tick)
        void CheckLiveness(LivenessMap& liveness, RoomTime now);

        void SendTo(ConnectionId connection, const String& text);
        /// The hub's `broadcast`: one shared frame for the connections of @p ids that are still open (hub thread)
        void BroadcastTo(Span<const ConnectionId> ids, const String& text);
        void CloseConnection(ConnectionId connection, const String& reason);

        /// A room message that can never be queued drops its recipient: the protocol has no way to skip one, so the client would go
        /// on out of step
        static void DropForOversizedMessage(WebSocketConnection& connection, size_t textBytes);

        [[nodiscard]] WebSocketHandler::ConnectionPtr FindConnection(ConnectionId connection);
        [[nodiscard]] RoomTime Now() const;

        const SeatedGameRegistry& _registry;
        // The clocks and the random source are moved out of the settings argument before `_settings` takes the rest, so they come first
        const MoveOnlyFunction<RoomTime()> _clock;
        const RandomFn _random;  // the hub thread draws from it through a forwarding function, so a restarted server keeps it
        const MoveOnlyFunction<int64_t()> _unixSeconds;
        const UniquePtr<IRoomStore> _store;  // called by the store worker only
        const RoomServerSettings _settings;
        const bool _passAddress;  // the hub applies per-address rules: a limit of sockets per address, or an address behind trusted proxies

        Mutex _connectionsMutex{BE_LOCK_SITE("Room connections")};
        HashMap<ConnectionId, WebSocketHandler::ConnectionPtr> _connections;  // open connections by id; guarded by _connectionsMutex
        bool _draining = false;                                               // Stop() is telling the clients; guarded by _connectionsMutex
        ConditionVariable _connectionsChanged;                                // a connection ended (with _connectionsMutex); Stop() waits here during the drain

        Mutex _queueMutex{BE_LOCK_SITE("Room event queue")};  // guards the queue, its byte count, _recordsReady and _stopping
        ConditionVariable _hubWake;                           // the hub thread waits here for an event, a record result, the tick or the stop
        ConditionVariable _notFull;                           // a reader waits here while the queue is full
        Fifo<Event> _queue;
        size_t _queueBytes = 0;
        bool _recordsReady = false;
        bool _stopping = false;
        // From Start() to Stop(), null without records; the hub thread, which both calls frame, submits to it and takes its results
        UniquePtr<RoomStoreWorker> _storeWorker;
        Thread _hubThread;
        // The recipients of one BroadcastTo, found under one lock and queued outside it; touched by the hub thread only
        Vector<WebSocketHandler::ConnectionPtr> _broadcastTargets;

        WebSocketListener _listener;  // last: it is destroyed first, and its threads use the members above
    };

}  // namespace BECore
