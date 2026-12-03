#pragma once

#include <BECore/Types/Types.h>
#include <Rooms/RoomTypes.h>
#include <chrono>
#include <cstddef>

namespace BECore {

    /// The limits of a room server. They are the defaults of RoomHubSettings; a test overrides them there.
    namespace RoomLimits {
        /// A client message longer than this is refused before it is parsed. It also bounds the nesting of a JSON bomb.
        inline constexpr size_t kMaxMessageBytes = 16 * 1024;

        /// The deepest nesting of arrays and objects a client's message may have (`options` and `action` are game data, but no game's is deep). Copying and dumping a
        /// value recurses once per level, and a message of kMaxMessageBytes could otherwise be 8000 levels deep, on a reader thread with a small stack
        inline constexpr size_t kMaxClientJsonDepth = 32;

        /// A message from the server that a client reads: its views are small, but a game's view may grow (the opposite direction is
        /// bounded by kMaxMessageBytes, which a client's `action` has to fit)
        inline constexpr size_t kMaxServerMessageBytes = 1024 * 1024;

        /// The deepest nesting of arrays and objects a client accepts in a message from the server. The parser reads a deeper one
        /// without recursion, but copying the game's `view` or `actions` out of it recurses once per level and a bomb in 1 MiB
        /// would overflow the stack
        inline constexpr size_t kMaxServerJsonDepth = 128;

        /// The most public options a `lobby` message may carry, written by a room or read by a client (a bound on the work)
        inline constexpr size_t kMaxLobbyOptions = 16;

        /// The most seats a `lobby` message may list when a client reads it (a bound on the work, not a limit of any game)
        inline constexpr size_t kMaxLobbySeats = 64;

        /// A player name in UTF-8 bytes, after trimming; printable text
        inline constexpr size_t kMinNameBytes = 1;
        inline constexpr size_t kMaxNameBytes = 24;

        /// The name of a game in `create_room`
        inline constexpr size_t kMaxGameNameBytes = 64;

        /// A room code: characters of the alphabet below (no I, O, 0 and 1), upper case
        inline constexpr size_t kRoomCodeLength = 5;
        inline constexpr StringView kRoomCodeAlphabet = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";

        /// A reconnect token: 128 random bits as lower-case hexadecimal
        inline constexpr size_t kTokenLength = 32;

        /// An account ticket (.claude/rules/rooms-accounts.md): the whole text in bytes, bounded before anything is computed over it
        inline constexpr size_t kMaxTicketBytes = 512;

        /// How far ahead of the server's clock a ticket may expire: it bounds what a leaked one is worth and how long its nonce is kept
        inline constexpr std::chrono::seconds kMaxTicketLifetime{600};

        /// The shortest secret that signs tickets
        inline constexpr size_t kMinTicketSecretBytes = 32;

        /// The account id and the nonce of a ticket: lower-case hexadecimal characters
        inline constexpr size_t kAccountIdLength = 32;

        /// The redeemed, unexpired tickets a verifier remembers
        inline constexpr size_t kMaxUsedTickets = 16384;

        /// What a record rule may leave as the `data` of one account, in bytes and in nesting; a record past either is not stored. The text goes
        /// back to its owner inside a message, whose size and nesting a client bounds
        inline constexpr size_t kMaxRecordDataBytes = 8 * 1024;
        inline constexpr size_t kMaxRecordJsonDepth = 32;

        inline constexpr size_t kMaxRooms = 64;
        inline constexpr size_t kMaxConnections = 512;

        /// The token bucket of one connection: this many messages at once, then this many per second
        inline constexpr int kRateBurst = 20;
        inline constexpr double kRatePerSecond = 10.0;

        /// A connection is closed after this many `rate_limited` answers in a row
        inline constexpr int kMaxRateLimitedInRow = 5;

        /// A connection is closed after this many failed `join_room` in a row (an unknown code or a bad token: guessing)
        inline constexpr int kMaxFailedJoinsInRow = 5;

        /// Rooms that connections of one address may have at once (0 in the settings: no limit)
        inline constexpr size_t kMaxRoomsPerAddress = 4;

        /// The failed-join budget of one address (a wrong code, a bad token, a code or token that cannot exist): this many at once, then one per refill
        inline constexpr int kAddressJoinBurst = 10;
        inline constexpr std::chrono::seconds kAddressJoinRefill{30};

        /// The same for the whole server, whatever the addresses
        inline constexpr int kServerJoinBurst = 100;
        inline constexpr std::chrono::seconds kServerJoinRefill{6};

        /// The most rooms one `rooms` answer lists (a bound on the wire and on the work of a `list_rooms`); `more` says it was cut
        inline constexpr size_t kMaxListedRooms = 20;

        /// The `list_rooms` bucket of one connection: this many at once, then one per refill (a list is not a join, so it spends no failed-join budget)
        inline constexpr int kListBurst = 5;
        inline constexpr std::chrono::seconds kListRefill{2};

        /// The bucket of one connection for `get_record` and `delete_account`: this many at once, then one per refill (each one costs the storage)
        inline constexpr int kRecordBurst = 5;
        inline constexpr std::chrono::seconds kRecordRefill{2};

        /// A room in the lobby that has had no message but `ping` for this long is closed (0 in the settings: never)
        inline constexpr std::chrono::minutes kLobbyTimeout{15};

        /// A connection that is in no room is closed after this long without a message
        inline constexpr std::chrono::seconds kIdleTimeout{30};

        /// A player whose connection dropped keeps the seat for this long; then a computer plays it until the player returns
        inline constexpr std::chrono::seconds kReconnectGrace{30};

        /// A room whose humans are all gone or away for this long is closed
        inline constexpr std::chrono::minutes kAbandonedTimeout{10};

        /// The pause between two moves of computers in one room
        inline constexpr std::chrono::milliseconds kComputerDelay{800};

        /// How long a person's seat that has to act may stay silent before the game's computer makes one move for it; 0 is no limit
        inline constexpr std::chrono::milliseconds kTurnLimit{0};

        /// The longest turn limit a room takes (a longer one in RoomTimings is cut to it), so also the most that a reader accepts as a `turnLimitMs`
        /// or as the time left in a `view`
        inline constexpr std::chrono::hours kMaxTurnLimit{24};

        /// The shortest turn limit above 0 that a host may ask for its room: long enough that a host cannot make a table play itself
        inline constexpr std::chrono::seconds kMinHostTurnLimit{10};
    }  // namespace RoomLimits

    /// The times a room works with (RoomLimits by default)
    struct RoomTimings {
        /// A player whose connection dropped keeps the seat this long; then a computer plays it until the player returns
        std::chrono::milliseconds reconnectGrace = RoomLimits::kReconnectGrace;
        /// A room whose humans are all away for this long is closed
        std::chrono::milliseconds abandonedTimeout = RoomLimits::kAbandonedTimeout;
        /// The pause between two moves of computers
        std::chrono::milliseconds computerDelay = RoomLimits::kComputerDelay;
        /// The time a person's seat has for a move before the computer makes that one move; 0 is no limit (Room cuts it to 0..kMaxTurnLimit)
        std::chrono::milliseconds turnLimit = RoomLimits::kTurnLimit;
    };

    /// The limits one hub runs with (RoomLimits by default)
    struct RoomHubSettings {
        size_t maxMessageBytes = RoomLimits::kMaxMessageBytes;
        size_t maxRooms = RoomLimits::kMaxRooms;
        size_t maxConnections = RoomLimits::kMaxConnections;
        int rateBurst = RoomLimits::kRateBurst;
        double ratePerSecond = RoomLimits::kRatePerSecond;
        int maxRateLimitedInRow = RoomLimits::kMaxRateLimitedInRow;
        int maxFailedJoinsInRow = RoomLimits::kMaxFailedJoinsInRow;
        std::chrono::milliseconds idleTimeout = RoomLimits::kIdleTimeout;
        /// Rooms created by connections of one address that still exist; 0 is no limit. Needs the address given to OnConnected
        size_t maxRoomsPerAddress = RoomLimits::kMaxRoomsPerAddress;
        /// The failed-join budgets: one per address (needs the address) and one for the server; a refill of zero never refills
        int addressJoinBurst = RoomLimits::kAddressJoinBurst;
        std::chrono::milliseconds addressJoinRefill = RoomLimits::kAddressJoinRefill;
        int serverJoinBurst = RoomLimits::kServerJoinBurst;
        std::chrono::milliseconds serverJoinRefill = RoomLimits::kServerJoinRefill;
        /// The most rooms one `rooms` answer lists (at most RoomLimits::kMaxListedRooms, which the hub clamps it to)
        size_t maxListedRooms = RoomLimits::kMaxListedRooms;
        /// The `list_rooms` bucket of one connection; a refill of zero never refills
        int listBurst = RoomLimits::kListBurst;
        std::chrono::milliseconds listRefill = RoomLimits::kListRefill;
        /// The bucket of one connection for `get_record` and `delete_account`; a refill of zero never refills
        int recordBurst = RoomLimits::kRecordBurst;
        std::chrono::milliseconds recordRefill = RoomLimits::kRecordRefill;
        /// A lobby with no message but `ping` for this long is closed (`left {lobby_timeout}`); 0 is never
        std::chrono::milliseconds lobbyTimeout = RoomLimits::kLobbyTimeout;
        /// The times of every room of the hub; `turnLimit` is what a room gets when its host asks for none of its own
        RoomTimings timings;
        /// The bounds of a limit above 0 that a host asks with `create_room.turnLimitMs`; one outside them is refused (`turn_limit_refused`), never
        /// cut. They bound the host alone, not `timings.turnLimit`. A maximum of 0 lets no host choose: a `create_room` that names any limit is
        /// refused. Below RoomLimits::kMaxTurnLimit the maximum is a cap, and then asking for no limit (0) is refused too while the server has a
        /// limit of its own
        std::chrono::milliseconds minHostTurnLimit = RoomLimits::kMinHostTurnLimit;
        std::chrono::milliseconds maxHostTurnLimit = RoomLimits::kMaxTurnLimit;
    };

}  // namespace BECore
