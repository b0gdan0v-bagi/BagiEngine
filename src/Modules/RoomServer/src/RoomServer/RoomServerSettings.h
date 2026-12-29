#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <RemoteControl/Socket.h>
#include <RemoteControl/WebSocketHandshake.h>
#include <RoomStore/IRoomStore.h>
#include <RoomStore/RoomStoreWorker.h>
#include <Rooms/RoomLimits.h>
#include <chrono>
#include <cstddef>
#include <cstdint>

namespace BECore {

    /// The transport allows this many sockets above the hub's own limit, for connections that are still in their handshake
    inline constexpr size_t kHandshakeConnectionReserve = 64;

    /// The path a plain `GET` answers 200 `ok` on, for the health check of a hosting platform (HandshakePolicy::healthPath)
    inline constexpr const char* kRoomServerHealthPath = "/healthz";

    /// Everything a RoomWebSocketServer is configured with. The defaults are the limits of the room server (RoomServer/CLAUDE.md);
    /// a test overrides what it needs, and a server executable fills the struct from its arguments or its environment
    struct RoomServerSettings {
        /// 0 picks a free port (RoomWebSocketServer::GetPort() tells which)
        uint16_t port = 0;

        /// The loopback or every address. A public server binds every address and sets the policy below to a public one
        SocketBind bind = SocketBind::Loopback;

        /// Who may open a connection: the loopback checks, or an origin allow-list (`RemoteControl/CLAUDE.md`, "Security")
        HandshakePolicy policy;

        /// Open sockets, handshakes included. The hub limits the connections it knows (`hub.maxConnections`, answered with `server_full`) and
        /// this is above it, so a connection still in its handshake has room and the hub's answer comes first
        size_t maxConnections = RoomLimits::kMaxConnections + kHandshakeConnectionReserve;

        /// Open sockets of one client address; 0 turns it off (behind a proxy every client has the proxy's address)
        size_t maxConnectionsPerAddress = 32;

        /// What one connection may hold in its send queue before it is dropped: the messages of a room are small
        size_t maxOutboxBytes = 1024 * 1024;

        /// How long a client has to complete the handshake after it connected, on the real clock, not `clock`
        std::chrono::milliseconds handshakeTimeout = kDefaultHandshakeTimeout;

        /// The limits of the hub (a message over `hub.maxMessageBytes` is closed with 1009 by the transport, before it is buffered)
        RoomHubSettings hub;

        /// How often the hub thread ticks when nothing arrives (real time)
        std::chrono::milliseconds tickInterval{50};

        /// A connection from which nothing arrived for this long gets a WebSocket ping, and one that stays silent for twice as long is dropped
        /// (the hub then sees it leave). It finds half-open connections, which would keep a seat "connected" for ever. 0 turns it off. Judged
        /// with `clock`. A client has to answer pings (a browser does by itself)
        std::chrono::milliseconds pingInterval{20'000};

        /// How often the hub thread may log `Room server: <n> connections, <m> rooms`, and only when the numbers changed since the last such line. 0 turns it off.
        /// Judged with `clock`
        std::chrono::milliseconds statsLogInterval{0};

        /// How long Stop() waits, on the real clock, for the connections to end after it queued the close 1001 `server_stopping` on each of them (a connection that opens
        /// meanwhile gets it too). 0 sends no close frame: every connection is cut at once
        std::chrono::milliseconds shutdownGrace{0};

        /// What the hub is told the time is. Empty: the real clock (`steady_clock`). A test moves a manual clock instead of sleeping
        MoveOnlyFunction<RoomTime()> clock;

        /// Source of room codes, tokens and seeds. Empty: MakeSecureRandom()
        RandomFn random;

        /// The secret the page signs account tickets with (`.claude/rules/rooms-accounts.md`), RoomLimits::kMinTicketSecretBytes or more. Empty: the
        /// server takes no accounts and ignores a ticket
        String ticketSecret;

        /// The wall clock a ticket's expiry is judged by, unix seconds: not `clock`, which has no date. Empty: `system_clock`
        MoveOnlyFunction<int64_t()> unixSeconds;

        /// Where the records of players are kept (`.claude/rules/rooms-records.md`); the server calls it on a thread of its own. Empty: it keeps
        /// none. Without a ticket secret there is nobody to keep them for, and it is not called
        UniquePtr<IRoomStore> store;

        /// The retries and bounds of that thread
        RoomStoreWorkerSettings storeWorker;
    };

}  // namespace BECore
