#pragma once

#include <BECore/Time/Backoff.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <RoomClient/RoomTransport.h>
#include <Rooms/RoomErrors.h>
#include <Rooms/RoomProtocol.h>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>

namespace BECore {

    /// Error codes of the commands of RoomClient (the server's own codes come in events)
    namespace RoomClientErrors {
        /// The command does not fit the state of the client (Host while in a room, ChooseSeat without one, ...)
        inline constexpr StringView kWrongState = "wrong_state";
        /// No transport can be made here (no factory in the settings and no default one)
        inline constexpr StringView kTransportUnavailable = "transport_unavailable";
        /// The transport refused to start connecting (a bad address, `wss://` on a desktop platform without a TLS backend); the message says why
        inline constexpr StringView kConnectFailed = "connect_failed";
        /// An event: a text from the server that is not a well-formed message (it is dropped)
        inline constexpr StringView kBadServerMessage = "bad_server_message";
        /// Resume() was given a session that cannot be one (no room, no token, a malformed code or token)
        inline constexpr StringView kInvalidSession = "invalid_session";
    }  // namespace RoomClientErrors

    /// Why a connection ended for good, as the `code` of the event `Closed` (empty: an ordinary close, the message says what the transport saw)
    namespace RoomClientCloseReasons {
        /// The server does not know the room or the token any more (`unknown_room`, `bad_token`): it was closed, or the player left
        inline constexpr StringView kRoomGone = "room_gone";
        /// Another device took the seat (`left {replaced}`); this one does not fight for it
        inline constexpr StringView kReplaced = RoomCloseReasons::kReplaced;
        /// The server closed with 1008 (the code is the server's own reason, `rate_limited` or `too_many_failed_joins`, when it gave one):
        /// the client broke its limits, and trying again would be the same abuse
        inline constexpr StringView kRateLimited = RoomCloseReasons::kRateLimited;
        /// The connection was not back within `reconnectGiveUp`
        inline constexpr StringView kGaveUp = "gave_up";
        /// The first connection did not open within `connectTimeout`
        inline constexpr StringView kConnectTimeout = "connect_timeout";
    }  // namespace RoomClientCloseReasons

    /// How many events wait for DrainEvents() before the oldest is dropped
    inline constexpr size_t kMaxQueuedRoomClientEvents = 256;

    /// The defaults of a real client; a test passes small ones
    struct RoomClientSettings {
        /// Makes the transport of a connection; empty uses MakeDefaultRoomTransport()
        RoomTransportFactory transportFactory;
        /// Nothing came for this long: a `ping` goes out (one at a time). 0 turns the heartbeat off
        std::chrono::milliseconds pingInterval = std::chrono::seconds(10);
        /// Nothing at all came for this long: the connection is lost. 0 turns the check off
        std::chrono::milliseconds silenceLimit = std::chrono::seconds(35);
        /// A transport that has not opened after this long counts as lost (or as a failed connect, outside a room)
        std::chrono::milliseconds connectTimeout = std::chrono::seconds(15);
        /// The wait before the first new connection after a loss; it doubles for every attempt that fails, up to backoffMax
        std::chrono::milliseconds backoffStart = std::chrono::milliseconds(500);
        std::chrono::milliseconds backoffMax = std::chrono::seconds(4);
        /// The client stops trying this long after the first loss (the server's abandoned-room time)
        std::chrono::milliseconds reconnectGiveUp = std::chrono::minutes(10);
        /// Whether a connection lost in a room is brought back by itself
        bool reconnect = true;
    };

    /// Where the client is in its life
    CORE_ENUM(RoomClientState, uint8_t,
              Disconnected,  // no connection
              Connecting,    // the transport is opening
              Connected,     // the connection is open, no room (before `joined`, after `left`, after an error of a Host / Join)
              InRoom,        // `joined` came: the lobby and the view follow
              Reconnecting   // the connection of a room was lost (or Resume() is under way): waiting to retry, or the new one is opening
    )

    CORE_ENUM(RoomClientEventKind, uint8_t,
              Connected,       // the transport opened
              Joined,          // `joined`: a room was created or entered
              LobbyChanged,    // GetLobby() changed
              ViewChanged,     // GetViewText() / GetActionsText() changed
              Error,           // `error` from the server, or a bad server message: code, message, ref
              Left,            // `left`: no longer in the room, code is the reason
              ConnectionLost,  // the connection of a room ended: willRetry says whether the client will bring it back (else Closed follows)
              Resumed,         // the new connection is in the room again (`joined` by token); the lobby and the view follow
              Closed,          // the connection ended for good: code is the reason (RoomClientCloseReasons), closeCode, message
              RoomList,        // `rooms`: GetRoomList() was replaced by the answer to ListRooms()
              RecordChanged,   // `record`: GetRecord() was replaced, by the answer to RequestRecord() or after a match was stored
              AccountDeleted   // `account_deleted`: the answer to DeleteAccount()
    )

    /// One thing the game may want to show or react to
    struct RoomClientEvent {
        RoomClientEventKind kind = RoomClientEventKind::Closed;
        /// Error: the code. Left: the reason. Closed: why it ended for good (RoomClientCloseReasons or an error code of the server), empty for an ordinary close
        String code;
        /// Error: the server's text. Closed, ConnectionLost: the reason of the close
        String message;
        /// Error: the type of the message it answers; empty when the server gave none
        String ref;
        /// Closed, ConnectionLost: the code of the close
        uint16_t closeCode = kRoomTransportAbnormalClosure;
        /// ConnectionLost: the client will reconnect by itself
        bool willRetry = false;
    };

    /// What it takes to come back into a room after the client was closed: plain data the game can save. **The token is the player's
    /// secret** (whoever has it takes the seat); the server keeps it only while the player has not left.
    struct RoomSession {
        String url;
        String room;
        String token;

        [[nodiscard]] bool IsValid() const {
            return !room.empty() && !token.empty();
        }
    };

    /**
     * @brief The client of a room server: hosts or joins a room, follows the lobby and the view, sends the player's actions.
     *
     * A game component owns one and calls Poll() once per frame **on the main thread**, then DrainEvents(); no callback ever comes from
     * a network thread, so nothing is locked. The client keeps `view` and `actions` as compact JSON text and reads no game: the
     * server is authoritative and the client only tells the game when something changed. The commands are asked of the server and their
     * outcome comes as events (`Joined`, `Error`, ...); a command returns an error itself only when it cannot be sent at all.
     *
     * One connection at a time. Host() and Join() open it (or use the open one, after an error or `left`, when the address is the same).
     * After the first message the state goes Connecting, Connected, InRoom. A `left` from the server leaves the connection open
     * (Connected). Leave() asks to leave the room, Disconnect() closes.
     *
     * **Heartbeat and reconnect** (RoomClient/CLAUDE.md, "Heartbeat and reconnect"). The client sends `ping` after pingInterval of silence
     * and counts the connection lost after silenceLimit of nothing at all (any text is life; the room protocol is used because a
     * browser shows a script no WebSocket ping). A connection lost in a room goes to Reconnecting and is retried with the token until
     * Resumed, a stop rule (RoomClientCloseReasons) or reconnectGiveUp; the old room, lobby and view stay readable meanwhile, and
     * commands that need the room are `wrong_state`. Resume() does the same for a session saved by an earlier run. The end is one
     * `Closed` and the state Disconnected.
     *
     * Not thread-safe: use it from one thread.
     */
    class RoomClient {
    public:
        explicit RoomClient(RoomClientSettings settings = {});
        ~RoomClient();

        RoomClient(const RoomClient&) = delete;
        RoomClient& operator=(const RoomClient&) = delete;

        /// Opens a connection to @p url and creates a room of @p game with the player @p name; @p optionsJson, the text of one JSON object, goes to the game's
        /// Start() (`invalid_params` for any other text, before any connection). @p isPublic asks the server to list the room for ListRooms() (a server that does not know the member keeps the room
        /// private). `wrong_state` unless Disconnected, or Connected to the same @p url with no room and no request pending.
        ///
        /// @p turnLimit asks for the room's own turn limit: nothing takes the server's, 0 asks for none; one outside 0..RoomLimits::kMaxTurnLimit is
        /// `invalid_params`, before any connection. A server that does not let the host have it answers with the event `Error turn_limit_refused`
        /// (`ref: create_room`): no room, the state stays Connected. What the room runs is GetLobby().turnLimit, and GetRoomList().rooms[i].turnLimit
        /// before a join (0: none). A server that does not know the request ignores it, so the lobby then lacks the asked value
        ///
        /// @p ticket, when not empty, asks for a seat with an account (`.claude/rules/rooms-accounts.md`); one over RoomLimits::kMaxTicketBytes is
        /// `invalid_params`, before any connection. It is single use, so every call takes a fresh one. A server that refuses it refuses the request
        /// (the event `Error` with a `ref`; the same connection serves a retry without it); one that takes no tickets ignores it: HasAccount() tells.
        /// It is a secret: the client keeps it only until the message has gone out or the attempt has ended
        [[nodiscard]] std::expected<void, ControlError> Host(StringView url, StringView game, StringView name, StringView optionsJson = "{}", bool isPublic = false,
                                                             Optional<std::chrono::milliseconds> turnLimit = std::nullopt, StringView ticket = {});

        /// Opens a connection to @p url and enters the room @p code (any case) as a new member named @p name. Same states as Host(), and @p ticket as
        /// there. A code that cannot be a room code is `unknown_room` at once, without a connection
        [[nodiscard]] std::expected<void, ControlError> Join(StringView url, StringView code, StringView name, StringView ticket = {});

        /// Asks @p url for the public rooms of @p game; the answer is the event `RoomList` and GetRoomList(). Same states as Host(). It is not a
        /// join: the state stays Connected (no room, no reconnect) and the same connection serves a Join() of a listed code or another
        /// ListRooms(). The server answers a list at most once per `RoomLimits::kListRefill` on average (then `Error rate_limited` with
        /// `ref: list_rooms`, the connection stays open), so a screen asks again no faster than that
        [[nodiscard]] std::expected<void, ControlError> ListRooms(StringView url, StringView game);

        /// Asks for the record of an account in @p game (`.claude/rules/rooms-records.md`); the answer is the event `RecordChanged` and GetRecord().
        /// With a @p ticket it is the record of the ticket's account; without one of the account of this player's seat, so outside a room an empty
        /// ticket is `invalid_params`. Disconnected or Connected as ListRooms(), or InRoom over the room's connection when @p url is its address;
        /// `wrong_state` otherwise. A refusal is the event `Error` with `ref: get_record`. @p ticket is bounded and secret as in Host()
        [[nodiscard]] std::expected<void, ControlError> RequestRecord(StringView url, StringView game, StringView ticket = {});

        /// Asks the server to remove what it keeps of the ticket's account, in every game; the answer is the event `AccountDeleted`, a refusal
        /// `Error` with `ref: delete_account` (another try takes a new ticket). Same states as RequestRecord(), but a ticket is always needed, in a
        /// room too (`invalid_params`): a deletion cannot be undone
        [[nodiscard]] std::expected<void, ControlError> DeleteAccount(StringView url, StringView ticket);

        /// Asks for a seat. In a room only (`wrong_state`). GetSeat() shows the asked seat at once; it is the player's when a `lobby` moves the player
        /// there, and a refusal (`Error`, `ref: choose_seat`) takes the request back. An `Error rate_limited` without a `ref` does not say what was
        /// refused, so GetSeat() goes back to the seat the server last gave; a `view` always names it
        [[nodiscard]] std::expected<void, ControlError> ChooseSeat(int seat);

        /// The host asks to start the game. In a room only
        [[nodiscard]] std::expected<void, ControlError> Start();

        /// Sends @p action to the game, stamped with the version of the last `view` (the server answers `stale_action` when the game moved
        /// on). @p actionJson is the text of one JSON object (`invalid_params` otherwise). `wrong_state` without a room and a view. The client never
        /// sends an action again by itself
        [[nodiscard]] std::expected<void, ControlError> SendAction(StringView actionJson);

        /// Asks to leave the room; the connection stays open and `left` follows. The session is forgotten at once. In a room only; while
        /// Reconnecting there is no connection to ask on, so it is Disconnect() plus the forgotten session
        [[nodiscard]] std::expected<void, ControlError> Leave();

        /// Comes back into the room of a session saved by an earlier run (GetSession()): connects to its address and joins by token. The
        /// state is Reconnecting at once, so the retry and give-up rules of a lost connection apply; `Resumed` is the success and
        /// `Closed {room_gone}` the answer of a server that no longer has the room or the token. Only Disconnected; `invalid_session`
        /// for a session that cannot be one, and the errors of Host() for a connection that cannot start
        [[nodiscard]] std::expected<void, ControlError> Resume(const RoomSession& session);

        /// Closes the connection (gracefully) in any state, stops any retry, and forgets the room but not the session. `Closed` is queued
        /// at once, the state is Disconnected, and a new Host() may follow without waiting for the old connection to finish
        void Disconnect();

        /// Takes everything the transport has: parses it, updates the state and queues events, and runs the clocks (heartbeat, connect
        /// timeout, backoff, give-up) against @p now, the time of the frame
        void Poll(RoomTime now);

        /// Poll() with the steady clock
        void Poll();

        /// Appends the queued events to @p out in the order they happened and forgets them. Keep @p out as a member so it keeps its capacity
        void DrainEvents(Vector<RoomClientEvent>& out);

        [[nodiscard]] RoomClientState GetState() const {
            return _state;
        }

        [[nodiscard]] bool IsInRoom() const {
            return _state == RoomClientState::InRoom;
        }

        /// The code of the room; empty when not in one
        [[nodiscard]] const String& GetRoom() const {
            return _room;
        }

        /// The room's number for this player (0 when not in a room)
        [[nodiscard]] PlayerId GetPlayer() const {
            return _player;
        }

        /// The newest seat asked for and not answered yet (ChooseSeat()), else the one the server gave; -1 when not in a room
        [[nodiscard]] int GetSeat() const {
            return _askedSeats.empty() ? _confirmedSeat : _askedSeats.back();
        }

        /// Whether this player is in the room with an account, as the last `joined` said (the one of a return by token too); false without a room and
        /// after `AccountDeleted`
        [[nodiscard]] bool HasAccount() const {
            return _account;
        }

        /// The last `rooms` answer; empty before the first one, replaced by each answer, cleared when the room or the connection is forgotten
        [[nodiscard]] const RoomListMessage& GetRoomList() const {
            return _roomList;
        }

        /// The last `record`, of the game it names, empty inside when the server keeps nothing. Empty (no game) before the first one, after
        /// `AccountDeleted` and once the connection has ended
        [[nodiscard]] const RecordMessage& GetRecord() const {
            return _record;
        }

        /// Whether this player is the host: the seat the server gave is the one the lobby names as the host's. A seat only asked for does not count, so
        /// GetSeat() may differ from GetLobby().hostSeat while a request is unanswered
        [[nodiscard]] bool IsHost() const {
            return _host;
        }

        /// The last `lobby`; empty (no seats) when none has come
        [[nodiscard]] const LobbySnapshot& GetLobby() const {
            return _lobby;
        }

        /// Whether a `view` has come since the room was entered
        [[nodiscard]] bool HasView() const {
            return _hasView;
        }

        /// What the game says this seat sees and may send, as the compact JSON text of the server's value; `{}` and `[]` before the first `view`
        [[nodiscard]] const String& GetViewText() const {
            return _view;
        }

        [[nodiscard]] const String& GetActionsText() const {
            return _actions;
        }

        /// The game version of the last `view` (what SendAction stamps); 0 before the first
        [[nodiscard]] uint64_t GetViewVersion() const {
            return _viewVersion;
        }

        /// Whether the game of the last `view` is over
        [[nodiscard]] bool IsFinished() const {
            return _finished;
        }

        /// When this seat's turn time ends, on the clock of Poll(now); nullopt when the last `view` named none. It counts from the Poll()
        /// that took that view, so it is late by the network's delay: it is for a countdown, the server alone decides when the time is over
        [[nodiscard]] Optional<RoomTime> GetTurnDeadline() const {
            return _turnDeadline;
        }

        /// The room, the token and the address, valid from `joined` until `left` or Leave(); not valid before. It survives a lost connection
        /// and Disconnect() (that is its use). The game saves it to Resume() later; it is a secret
        [[nodiscard]] const RoomSession& GetSession() const {
            return _session;
        }

        /// The last error: a server `error`, a bad server message, or a connect that failed (empty code when none)
        [[nodiscard]] const ControlError& GetLastError() const {
            return _lastError;
        }

    private:
        /// @p awaitsJoin: the request is a `create_room` / `join_room` (its answer is `joined` or `error`); a list or a record request is not
        [[nodiscard]] std::expected<void, ControlError> BeginRequest(StringView url, String firstMessage, bool awaitsJoin = true);
        /// Makes and opens a transport for @p url; @p firstMessage goes out when it opens
        [[nodiscard]] std::expected<void, ControlError> StartConnection(StringView url, String firstMessage, bool awaitsJoin = true);
        [[nodiscard]] std::expected<void, ControlError> RequireRoom() const;
        std::expected<void, ControlError> SendToServer(const ClientMessage& message);
        /// Removes the leading requests of _askedSeats that ask for the confirmed seat
        void DropSettledRequests();
        /// Sets _host by the confirmed seat and the last lobby
        void UpdateHost();
        /// @p seatSuffices: in a room the request means something without @p ticket, the one @p message carries
        [[nodiscard]] std::expected<void, ControlError> SendRecordRequest(StringView url, const ClientMessage& message, StringView ticket, bool seatSuffices);

        void HandleTransportEvent(const RoomTransportEvent& event);
        void HandleText(StringView text);
        void OnJoined(JoinedMessage&& message);
        void OnLobby(LobbyMessage&& message);
        void OnView(ViewMessage&& message);
        void OnError(ErrorMessage&& message);
        void OnLeft(LeftMessage&& message);
        void OnRoomList(RoomListMessage&& message);
        void OnRecord(RecordMessage&& message);
        void OnAccountDeleted();
        void OnTransportClosed(const RoomTransportEvent& event);
        /// The connection is over (the transport is gone or on its way out): reconnect, or end for good
        void OnConnectionEnded(uint16_t closeCode, StringView reason, StringView endCode = {});
        void ScheduleRetry();
        void StartAttempt();
        /// Ends the client for good: forgets the room, Disconnected, the event Closed
        void GiveUp(StringView code, StringView message, bool forgetSession, uint16_t closeCode = kRoomTransportAbnormalClosure);
        void CheckTimers();
        /// Tells a main loop that runs on demand when the next Poll() has something to do by time alone (`BECore/Time/CLAUDE.md`)
        void WakeAtNextTimer() const;
        /// Forgets what belongs to the transport that is gone (the first message, the clocks of the connection, the record it brought)
        void ResetConnection();
        /// Forgets the retry state: the first loss, the next attempt, the failures
        void ClearReconnect();
        void ForgetRoom();
        /// Hands the transport to _retired after a graceful Close()
        void Retire();
        /// Hands the transport to _retired after Abort()
        void RetireAborted();

        void Emit(RoomClientEventKind kind, StringView code = {}, StringView message = {}, StringView ref = {}, uint16_t closeCode = kRoomTransportAbnormalClosure, bool willRetry = false);

        RoomClientSettings _settings;
        /// The waits between the attempts to reconnect
        Backoff<std::chrono::milliseconds> _backoff;

        UniquePtr<IRoomTransport> _transport;
        /// Transports that were told to close: polled until their Closed, then freed. Never freed earlier, because the destructor of one
        /// waits for its reader, which may be inside a name lookup that nothing can interrupt
        Vector<UniquePtr<IRoomTransport>> _retired;
        RoomClientState _state = RoomClientState::Disconnected;
        String _url;
        /// Sent when the transport opens
        String _firstMessage;
        /// The steady messages are written here and keep the capacity. Every transport copies the text inside SendText() and none calls
        /// back into the client from it, so the next message may overwrite this one
        String _sendScratch;
        /// Whether the first message is a join (sets _awaitingJoin when it goes out)
        bool _firstMessageAwaitsJoin = true;
        /// A create_room or join_room was sent and has no answer (`joined` or `error`) yet
        bool _awaitingJoin = false;
        /// The transport has reported Opened
        bool _transportOpened = false;

        // The clocks, all against the `now` of Poll(); an empty one is armed by the next Poll(), since a command knows no time
        RoomTime _now{};
        /// Since when the transport has been opening
        Optional<RoomTime> _connectStart;
        /// The last time anything came from the server, and whether a `ping` since then is still unanswered
        RoomTime _lastReceived{};
        bool _pingOutstanding = false;
        /// Reconnecting: when the connection was first lost, when the next attempt is due (empty while one is under way)
        Optional<RoomTime> _lostAt;
        Optional<RoomTime> _retryAt;
        /// Why the connection will end for good when the transport's Closed arrives (`replaced`); the code of that Closed event
        String _endReason;

        String _room;
        PlayerId _player = 0;
        /// The seat the server last gave
        int _confirmedSeat = -1;
        /// The seats asked for on this connection and not answered, oldest first
        Vector<int> _askedSeats;
        bool _host = false;
        bool _account = false;
        LobbySnapshot _lobby;
        RoomListMessage _roomList;
        RecordMessage _record;
        bool _hasView = false;
        /// Reads the server's texts and checks the documents the caller passes in; nothing keeps a view of it
        JsonTape _tape;
        String _view = "{}";
        String _actions = "[]";
        uint64_t _viewVersion = 0;
        bool _finished = false;
        Optional<RoomTime> _turnDeadline;
        RoomSession _session;
        ControlError _lastError;

        Vector<RoomClientEvent> _events;
        /// Where PollEvent() writes: a member, so the buffers keep their capacity
        RoomTransportEvent _polled;
    };

}  // namespace BECore
