#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <Rooms/RateLimiter.h>
#include <Rooms/Room.h>
#include <Rooms/RoomLimits.h>
#include <Rooms/RoomRecords.h>
#include <Rooms/RoomTicket.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    /// Where the hub's output goes. Both calls are made from inside OnConnected / OnMessage / OnDisconnected / Tick, on the caller's
    /// thread; a sink must not call back into the hub.
    struct HubSink {
        /// A text message for a connection. The text is valid for the call only: the hub reuses its buffer for the next message, so a
        /// sink that keeps it copies it.
        MoveOnlyFunction<void(ConnectionId, const String&)> send;
        /// Optional: one text for several connections, so a transport encodes it once. Same lifetime rule as `send`; the ids are
        /// valid for the call only. Empty means the hub calls `send` for each id, in the order of the ids. Per connection the
        /// messages arrive in the order the hub produced them with either form.
        MoveOnlyFunction<void(Span<const ConnectionId>, const String&)> broadcast;
        /// The hub is done with the connection: the transport closes it (and need not report it with OnDisconnected, which would be
        /// ignored). The reason is one of RoomCloseReasons: the transport sends it as the close reason and picks the close code by it.
        MoveOnlyFunction<void(ConnectionId, String)> close;
    };

    /**
     * @brief The dispatcher of a room server: connections in, rooms behind them, texts out.
     *
     * Text in (OnMessage), text out (HubSink). No socket, no thread, no clock and no randomness of its own: the transport reports
     * connections and messages, the caller passes the time, the RandomFn makes room codes and seeds. **Single-threaded**: the caller
     * serializes every call (the server posts transport events to a queue that one thread drains, like ControlService).
     *
     * Nothing a client sends is trusted, and a handler never throws: every failure is an `error` message with a stable code
     * (RoomErrors). After every handled message and every Tick the hub flushes: for each member of the affected room it compares the
     * lobby revision and the game version with what that member was last sent, and sends `lobby` and `view` only when they moved, so
     * the room logic never names who gets what.
     *
     * Each room has a turn limit of its own for its whole life: the settings' `timings.turnLimit`, or what its host asked for within the bounds
     * of the settings (RoomHubSettings::maxHostTurnLimit).
     *
     * The order of messages a client sees: `joined` first (to its owner only: it holds the secret token), then `lobby`, then `view`
     * (only once the game has started). An `error` answers the message that failed; a `stale_action` error is followed by the
     * current `view`. `left` is the last message before a connection is out of a room.
     */
    class RoomHub {
    public:
        /// @param registry Must outlive the hub; rooms create their games through it.
        RoomHub(const SeatedGameRegistry& registry, RoomHubSettings settings, RandomFn random, HubSink sink);

        /// The rooms draw from the hub's one RandomFn through a pointer to it, so the hub stays where it was made.
        RoomHub(const RoomHub&) = delete;
        RoomHub& operator=(const RoomHub&) = delete;

        /// Makes the hub take account tickets (.claude/rules/rooms-accounts.md): @p verifier judges the ticket of a `create_room` or of a
        /// `join_room` by name, and a refused ticket refuses the whole message. Without this call a ticket is ignored and every member is a
        /// guest. Call it before the first connection.
        void EnableAccounts(RoomTicketVerifier verifier);

        /// Makes the hub keep records (.claude/rules/rooms-records.md) for the games that have a record rule: it settles their matches and reads
        /// the numbers of their players through @p submit. After EnableAccounts and before the first connection
        void EnableRecords(RoomRecordSubmit submit);

        /// The answer to a request the hub submitted: sets the numbers in the rooms, sends what changed, answers the connection that asked (when it
        /// is still there) and pushes the `record` messages of an applied match
        void OnRecordResult(const RoomRecordResult& result, RoomTime now);

        /// A transport connection opened. Over the connection limit it is closed at once (`server_full`).
        /// @param address The client's address as an opaque string, empty when unknown (then no per-address rule applies to the
        /// connection). It is only compared, never logged or sent.
        void OnConnected(ConnectionId connection, RoomTime now, StringView address = {});

        /// A text message of a connection (untrusted, any bytes). An unknown connection is ignored.
        void OnMessage(ConnectionId connection, StringView text, RoomTime now);

        /// The connection dropped. In a lobby its member is removed; in a game the member is marked away (the grace, then a
        /// computer). An unknown connection (one the hub closed itself) is ignored.
        void OnDisconnected(ConnectionId connection, RoomTime now);

        /// Time passes: idle connections are closed, computers move, also for a person whose turn time is over (at most one move per room per call, and per `computerDelay`),
        /// rooms that are abandoned or have been finished for the abandoned timeout are closed, and what changed is sent.
        void Tick(RoomTime now);

        /// The addresses the hub keeps a failed-join budget for (for tests: it must not grow without bound)
        [[nodiscard]] size_t GetAddressCount() const {
            return _addresses.size();
        }

        [[nodiscard]] size_t GetRoomCount() const {
            return _rooms.size();
        }

        [[nodiscard]] size_t GetConnectionCount() const {
            return _connections.size();
        }

        [[nodiscard]] bool HasRoom(StringView code) const;

    private:
        struct Connection {
            RateLimiter limiter;
            /// The bucket of `list_rooms`: a list is cheap, but not free, and it is no join attempt
            RateLimiter listLimiter;
            /// The bucket of `get_record` and `delete_account`: each one costs the storage
            RateLimiter recordLimiter;
            /// The id of the record request the connection waits for; 0 when none
            uint64_t recordRequest = 0;
            /// The client's address, empty when unknown
            String address;
            RoomTime lastActivity{};
            int rateLimitedInRow = 0;
            int failedJoinsInRow = 0;
            /// The room it is in, empty when none
            String roomCode;
            PlayerId player = 0;
            /// What this connection was last sent (0 and false: nothing yet)
            uint64_t sentLobbyRevision = 0;
            bool sentView = false;
            uint64_t sentGameVersion = 0;
            int sentSeat = -1;
        };

        struct RoomEntry {
            UniquePtr<Room> room;
            /// The order of creation (the hub counts up), so a list is oldest first whatever the hash order
            uint64_t creation = 0;
            /// The `options` of `create_room` as compact text, handed to the game at `start`
            String options;
            /// The connections of the members that are connected, in the order they joined
            Vector<ConnectionId> connections;
            /// The address of the connection that created the room (empty: unknown)
            String address;
            /// The last message of a member other than `ping`, or the creation (the lobby timeout)
            RoomTime lastActivity{};
            /// Since when the game is finished (valid when finished is true)
            bool finished = false;
            RoomTime finishedAt{};
        };

        /// The document @p text (a message's `options` or `action`, empty for `{}`) read through the hub's tape: the view is good until the next call of
        /// a handler or of TapeDocument, and @p text must outlive it. Not valid when the text is no JSON (only a message built by hand can be)
        [[nodiscard]] JsonView TapeDocument(StringView text);

        /// What a new member that shows @p ticket is admitted with: nothing for a guest (no ticket, or a hub without accounts), else the claims
        /// of the verifier, or its refusal. Spends nothing: AdmitMember does, and the same handler calls both, or one ticket admits twice
        [[nodiscard]] std::expected<Optional<RoomTicketClaims>, ControlError> CheckTicket(StringView ticket);
        /// Room::AddMember under the account of @p claims, which CheckTicket gave. The ticket is spent only when the room took the member
        [[nodiscard]] std::expected<RoomMemberJoined, ControlError> AdmitMember(Room& room, StringView name, const Optional<RoomTicketClaims>& claims, RoomTime now);

        void HandleCreate(ConnectionId id, Connection& connection, const CreateRoomMessage& message, RoomTime now);
        void HandleJoin(ConnectionId id, Connection& connection, const JoinRoomMessage& message, RoomTime now);
        void HandleChooseSeat(ConnectionId id, Connection& connection, const ChooseSeatMessage& message, RoomTime now);
        void HandleStart(ConnectionId id, Connection& connection, RoomTime now);
        void HandleAction(ConnectionId id, Connection& connection, const ActionMessage& message, RoomTime now);
        void HandleLeave(ConnectionId id, Connection& connection, RoomTime now);
        /// `list_rooms`: the public rooms of the game that could take a member, oldest first, at most the cap; touches no room and no join budget
        void HandleList(ConnectionId id, Connection& connection, const ListRoomsMessage& message, RoomTime now);
        void HandleGetRecord(ConnectionId id, Connection& connection, const GetRecordMessage& message, RoomTime now);
        void HandleDeleteAccount(ConnectionId id, Connection& connection, const DeleteAccountMessage& message, RoomTime now);
        /// Whether the connection may have one more record request now; sends the refusal when not
        [[nodiscard]] bool AllowRecordRequest(ConnectionId id, Connection& connection, StringView ref, RoomTime now);
        /// Spends @p ticket on a record request and gives its account, or the refusal of the verifier. A hub that keeps records only
        [[nodiscard]] std::expected<String, ControlError> RedeemRecordTicket(StringView ticket);
        /// Hands out @p request as the one @p connection waits for
        void SubmitForConnection(ConnectionId id, Connection& connection, RoomRecordRequest request);
        /// Sends @p connection the answer to the request it waits for
        void AnswerRecordRequest(ConnectionId id, const RoomRecordResult& result);

        /// Sends `error`
        void SendError(ConnectionId id, const ControlError& error, StringView ref);
        void SendError(ConnectionId id, StringView code, StringView message, StringView ref);
        void SendText(ConnectionId id, const String& text);
        /// One text for @p ids: one `broadcast` call when the sink has it and there are several, else `send` per id
        void SendTextToMany(Span<const ConnectionId> ids, const String& text);
        /// Sends `error` for a failed join, counts it and closes the connection when the limit is reached. @p spendBudget takes a
        /// token of the failed-join budgets (false for the answer that an empty budget gave).
        void FailJoin(ConnectionId id, Connection& connection, const ControlError& error, RoomTime now, bool spendBudget = true);
        /// Whether the failed-join budgets of the connection's address and of the server both hold a token
        [[nodiscard]] bool JoinBudgetOpen(const Connection& connection, RoomTime now) const;
        void SpendJoinBudget(const Connection& connection, RoomTime now);
        /// Rooms that still exist and were created from @p address
        [[nodiscard]] size_t CountRoomsOf(StringView address) const;

        /// Whether the hub keeps records of @p game
        [[nodiscard]] bool KeepsRecordsOf(StringView game) const;
        /// Gives @p request its id, hands it out and returns the id
        uint64_t SubmitRecordRequest(RoomRecordRequest request);
        /// Asks for the number of the account a new member of @p room was admitted with
        void ReadNumber(const Room& room, const Optional<RoomTicketClaims>& claims);
        /// Hands out the match of the room, when it has one that is not settled
        void SettleMatch(RoomEntry& entry);
        /// Sends `record` to every connected member of a room of @p game whose account @p records holds
        void PushRecords(StringView game, Span<const RoomAccountRecord> records);

        /// Sends `lobby` and `view` to every connection of the room whose copy is out of date, and settles a match that has just ended
        void Flush(RoomEntry& entry, RoomTime now);
        /// Sends one member the current view, with what its turn has left at @p now
        void ResendView(ConnectionId id, Connection& connection, RoomEntry& entry, RoomTime now);

        RoomEntry* FindRoom(StringView code);
        void Detach(ConnectionId id, Connection& connection);
        /// Forgets the connection: its member is removed (lobby) or marked away (game), then the room is closed or flushed
        void DropConnection(ConnectionId id, RoomTime now);
        /// DropConnection, then tells the transport to close it
        void CloseConnection(ConnectionId id, StringView reason, RoomTime now);
        void CloseRoom(const String& code, StringView reason, RoomTime now);
        /// Closes the room when the room says so; true when it did
        bool CloseIfDone(const String& code, RoomTime now);
        [[nodiscard]] String MakeUnusedRoomCode();

        const SeatedGameRegistry& _registry;
        RoomHubSettings _settings;
        RandomFn _random;
        HubSink _sink;
        /// Nothing while the hub takes no tickets (EnableAccounts)
        Optional<RoomTicketVerifier> _accounts;
        /// Empty while the hub keeps no records (EnableRecords)
        RoomRecordSubmit _records;
        uint64_t _recordRequests = 0;
        /// What the hub keeps per client address while it has connections or a budget not yet refilled
        struct AddressState {
            RateLimiter joinBudget;
            size_t connections = 0;
        };

        RateLimiter _serverJoinBudget;
        uint64_t _roomsCreated = 0;
        HashMap<String, AddressState> _addresses;
        HashMap<ConnectionId, Connection> _connections;
        HashMap<String, UniquePtr<RoomEntry>> _rooms;
        // Lists of Tick and Flush, kept so that a tick of a server with nothing to do allocates nothing
        Vector<ConnectionId> _tickIdle;
        Vector<String> _tickCodes;
        Vector<ConnectionId> _flushIds;
        // The connections a Flush or a CloseRoom sends one text to; separate from _flushIds, which the pass over the room still reads
        Vector<ConnectionId> _broadcastIds;
        // Output buffers, kept so that a steady send allocates nothing: _lobbyText is the lobby text of one Flush, _sendScratch the
        // text of every other send
        String _sendScratch;
        /// The one tape of a handler: it reads the incoming text, then the `options` or `action` text of the message for the call; nothing keeps a view of it
        JsonTape _tape;
        String _lobbyText;
    };

}  // namespace BECore
