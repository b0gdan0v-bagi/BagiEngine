#pragma once

#include <Apps/SeatedAnswers.h>
#include <Apps/SeatedRecords.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <Rooms/RoomLimits.h>
#include <Rooms/RoomTypes.h>
#include <chrono>

namespace BECore {

    /// The version of the room protocol (`"v"` of every message). A change that an old client cannot read bumps it.
    inline constexpr int64_t kRoomProtocolVersion = 1;

    /// A document member with nothing in it: `options`, `action` or a view that a message or a call leaves out
    inline constexpr StringView kEmptyRoomDocument = "{}";

    /// The `type` of every message of the protocol
    namespace RoomMessageTypes {
        // client to server
        inline constexpr StringView kCreateRoom = "create_room";
        inline constexpr StringView kJoinRoom = "join_room";
        inline constexpr StringView kChooseSeat = "choose_seat";
        inline constexpr StringView kStart = "start";
        inline constexpr StringView kAction = "action";
        inline constexpr StringView kLeave = "leave";
        inline constexpr StringView kPing = "ping";
        inline constexpr StringView kListRooms = "list_rooms";
        inline constexpr StringView kGetRecord = "get_record";
        inline constexpr StringView kDeleteAccount = "delete_account";
        // server to client
        inline constexpr StringView kJoined = "joined";
        inline constexpr StringView kLobby = "lobby";
        inline constexpr StringView kView = "view";
        inline constexpr StringView kError = "error";
        inline constexpr StringView kLeft = "left";
        inline constexpr StringView kPong = "pong";
        inline constexpr StringView kRooms = "rooms";
        inline constexpr StringView kRecord = "record";
        inline constexpr StringView kAccountDeleted = "account_deleted";
    }  // namespace RoomMessageTypes

    // ---- Client to server -------------------------------------------------------------------------------------------------------

    /// `create_room {game, name, options?, public?, turnLimitMs?, ticket?}`: a new room; the sender takes the lowest seat and is the host
    struct CreateRoomMessage {
        String game;
        /// Already sanitised (SanitizePlayerName)
        String name;
        /// The compact text of an object (`{}` when the client sent none; empty is written as `{}`); the game reads it in Start(), untrusted
        String options;
        /// The host's wish that the room is listed for `list_rooms`; absent means false (the code is then known to its members only)
        bool isPublic = false;
        /// The turn limit the host asks for this room (RoomTimings::turnLimit), for the room's whole life, written as `turnLimitMs` whenever set:
        /// nothing takes the server's, 0 asks for none, above 0 is the room's own, at most RoomLimits::kMaxTurnLimit
        Optional<std::chrono::milliseconds> turnLimit;
        /// The account ticket of the sender (.claude/rules/rooms-accounts.md), 1 to RoomLimits::kMaxTicketBytes; empty is none. A secret: never logged
        String ticket;
    };

    /// `join_room {code, name, ticket?}` (a new member) or `join_room {code, token}` (a member returns). Exactly one of name and token is set.
    struct JoinRoomMessage {
        /// Normalised (upper case, NormalizeRoomCode)
        String code;
        /// Sanitised; empty for a reconnect
        String name;
        /// Well-formed (IsWellFormedToken); empty for a new member
        String token;
        /// As in CreateRoomMessage, for a new member only: a member that returns keeps its account, so a reconnect neither reads nor writes it
        String ticket;

        [[nodiscard]] bool IsReconnect() const {
            return !token.empty();
        }
    };

    /// `choose_seat {seat}`: any integer; the room says `invalid_seat` for one out of range
    struct ChooseSeatMessage {
        int64_t seat = 0;
    };

    /// `start {}`: the host starts the game
    struct StartMessage {};

    /// `action {version, action}`: @c version is the game version the client saw; @c action is an object for the game, untrusted
    struct ActionMessage {
        uint64_t version = 0;
        /// The compact text of an object (empty is written as `{}`)
        String action;
    };

    /// `leave {}`
    struct LeaveMessage {};

    /// `ping {}`
    struct PingMessage {};

    /// `list_rooms {game}`: the public rooms of one game that a connection in no room could join
    struct ListRoomsMessage {
        String game;
    };

    /// `get_record {game, ticket?}`: what the server keeps of the sender in one game (.claude/rules/rooms-records.md)
    struct GetRecordMessage {
        String game;
        /// The account ticket that says whose record, as in CreateRoomMessage; empty asks for the account of the sender's seat. A secret: never logged
        String ticket;
    };

    /// `delete_account {ticket}`: removes what the server keeps of the ticket's account
    struct DeleteAccountMessage {
        /// Always one, also from a member with an account: a deletion cannot be undone and wants fresh proof. A secret: never logged
        String ticket;
    };

    using ClientMessage =
        Variant<CreateRoomMessage, JoinRoomMessage, ChooseSeatMessage, StartMessage, ActionMessage, LeaveMessage, PingMessage, ListRoomsMessage, GetRecordMessage, DeleteAccountMessage>;

    /**
     * @brief Reads one text message of a client. Never throws, aborts or asserts, whatever the bytes are.
     *
     * Checks in this order: the size (@p maxBytes), no raw NUL byte (the JSON lexer takes it for the end of the text and would ignore
     * what follows), nesting not deeper than kMaxClientJsonDepth, the text is a JSON object, `v` is the integer kRoomProtocolVersion, `type`
     * is one of ClientMessage, then each field of that type. Members that the type does not read are ignored. Of two equal keys the first
     * counts, a byte order mark is refused, and a key written with an escape matches its name. The code of each refusal:
     * .claude/rules/rooms-protocol.md, "Error codes".
     *
     * A field is refused when it is missing or of a wrong type, a fractional or huge number, a negative `action.version`, an `options` that is
     * not an object, a `public` that is not a boolean, a `turnLimitMs` that is not an integer from 0 to RoomLimits::kMaxTurnLimit in milliseconds,
     * a `ticket` (of `create_room`, of a `join_room` by name, of `get_record` or of `delete_account`, which needs one) that is not a string of 1
     * to RoomLimits::kMaxTicketBytes bytes, a `game` that is empty or longer than kMaxGameNameBytes. So is a `join_room` with both or neither
     * of `name` and `token`. A name has to pass SanitizePlayerName(), a `code` has to be a room code and a `token` a well-formed one.
     *
     * @param text The message exactly as it came from the transport.
     * @param maxBytes The size limit (kMaxMessageBytes by default).
     */
    [[nodiscard]] std::expected<ClientMessage, ControlError> ParseClientMessage(StringView text, size_t maxBytes = RoomLimits::kMaxMessageBytes);

    /// The same over a tape of the caller's, which a connection's handler keeps so a message of a known shape allocates no tokens. @p tape borrows
    /// @p text and is used only during the call: the result owns its texts
    [[nodiscard]] std::expected<ClientMessage, ControlError> ParseClientMessage(JsonTape& tape, StringView text, size_t maxBytes = RoomLimits::kMaxMessageBytes);

    /// A public option of a room: a key and its value, a boolean or an integer (`IsPublicOptionValue`)
    struct PublicOptionRef {
        String key;
        JsonView value;
    };

    /// Whether @p value may stand in the public options of a room: a boolean, or an integer that fits 64 bits, signed or not
    [[nodiscard]] bool IsPublicOptionValue(JsonView value);

    /// Appends the options as the compact text of an object in alphabetical key order (of two equal keys the first of the document) to @p out,
    /// which is never cleared; nothing at all for no options. @p options is sorted; the values are written from their views
    void AppendPublicOptions(String& out, Vector<PublicOptionRef>& options);

    /// The `type` of a parsed message
    [[deprecated("unused by the engine, removed in the next major release")]] [[nodiscard]] StringView GetClientMessageType(const ClientMessage& message);

    /// Appends the text a client sends for @p message to @p out, which is never cleared (the inverse of ParseClientMessage; for clients and tests).
    /// The keys are in alphabetical order on purpose, as in the server messages below. An `options` or `action` is written as it is.
    void AppendClientMessage(String& out, const ClientMessage& message);

    /// The text of AppendClientMessage in a new String
    [[nodiscard]] String SerializeClientMessage(const ClientMessage& message);

    /**
     * @brief A player name as the server keeps it, or nullopt when it cannot be one.
     *
     * Valid UTF-8 (no overlong forms, surrogates or values above U+10FFFF), no control characters (U+0000 to U+001F, U+007F to U+009F,
     * the line and paragraph separators) and no format characters (General_Category Cf: zero-width and bidirectional controls, the byte
     * order mark, tags), at least one character that shows something, then the spaces at both ends removed, and kMinNameBytes to
     * kMaxNameBytes bytes left.
     */
    [[nodiscard]] Optional<String> SanitizePlayerName(StringView text);

    // ---- Server to client -------------------------------------------------------------------------------------------------------

    /// One seat in a `lobby` message
    struct LobbySeat {
        int seat = 0;
        SeatKind kind = SeatKind::Empty;
        /// The name of a human; not sent for the other kinds
        String name;
        /// Whether the human's connection is up; not sent for the other kinds
        bool connected = false;
        /// Whether the human is in the room with an account; written only when true and not sent for the other kinds. No message says which account
        bool account = false;
        /// The public number of the human's record (SeatedRecord::number); written only when set and not sent for the other kinds
        Optional<int64_t> number;
    };

    /// What a `lobby` message says, as plain data (the protocol knows nothing of the Room class that fills it)
    struct LobbySnapshot {
        String room;
        String game;
        RoomPhase phase = RoomPhase::Lobby;
        /// The seat of the host, or -1 when no human is left
        int hostSeat = -1;
        Vector<LobbySeat> seats;
        /// The public options of the room (`SeatedGameInfo::publicOptions`): the compact text of an object of booleans and integers, keys in alphabetical
        /// order; empty when the game names none. Not written when empty; a reader keeps only boolean and integer members.
        String options;
        /// The turn limit the room runs, the server's or the host's; 0 is none. Written as `turnLimitMs` only above 0, so a room without a limit
        /// sends nothing that a reader which refuses unknown members would trip over
        std::chrono::milliseconds turnLimit{0};
    };

    /// One room in a `rooms` message
    struct RoomListing {
        /// The code: the key of `join_room`, public by the host's choice
        String room;
        /// The name of the host
        String host;
        /// The humans in the room
        int taken = 0;
        /// The seat count of the game
        int seats = 0;
        bool started = false;
        /// The public options of the room, as the `lobby` message carries them (the text of an object, empty for none); not written when empty
        String options;
        /// The turn limit of the room, as the `lobby` message carries it; 0 is none and is not written
        std::chrono::milliseconds turnLimit{0};
    };

    /// What a `rooms` message says: the answer to `list_rooms`, as plain data
    struct RoomListMessage {
        String game;
        /// At most RoomLimits::kMaxListedRooms, the oldest room first
        Vector<RoomListing> rooms;
        /// The answer was cut at the cap: more rooms are open
        bool more = false;
    };

    // Every Append*Message appends to @p out and never clears it. Each writer opens a scratch scope of its own for the wire struct's
    // lists, so the heap `String` of the caller is the only memory that outlives it. The keys of
    // a message are in alphabetical order on purpose: those are the bytes of every message the protocol has written, and a client of another language may
    // rely on them, so a change of the order is a protocol decision of the owner.

    /// `joined {room, player, token, seat, host, account?}`. The token is a secret: this message goes to its owner only. @p account: the member is in the
    /// room with an account; written only when true
    void AppendJoinedMessage(String& out, StringView room, PlayerId player, StringView token, int seat, bool host, bool account = false);
    [[deprecated("use AppendJoinedMessage")]] [[nodiscard]] String MakeJoinedMessage(StringView room, PlayerId player, StringView token, int seat, bool host, bool account = false);

    /// `lobby {room, game, phase, host, seats:[{seat, kind, name?, connected?, account?, number?}], options?, turnLimitMs?}`; to every member when it changes
    void AppendLobbyMessage(String& out, const LobbySnapshot& lobby);
    [[deprecated("use AppendLobbyMessage")]] [[nodiscard]] String MakeLobbyMessage(const LobbySnapshot& lobby);

    /// `view {room, seat, version, finished, view, actions, timeLeftMs?}`: what the game says the seat sees and may send now (no hidden
    /// information of the others: the game's contract). @p viewJson and @p actionsJson are each exactly one JSON value, written as they are
    /// (compact text stays compact, blanks stay blanks), an @p actionsJson that is no array too; a text that is no value makes no valid message.
    /// @p timeLeft is what the receiving seat has left for its turn (Room::GetTurnTimeLeft), from 0 to RoomLimits::kMaxTurnLimit, written as
    /// `timeLeftMs`; nullopt leaves it out. It is for that seat alone: who has to act can be hidden from the others
    [[deprecated("use the overload that takes SeatedView and SeatedActions")]] void AppendViewMessage(String& out, StringView room, int seat, uint64_t version, bool finished, StringView viewJson,
                                                                                                      StringView actionsJson, Optional<std::chrono::milliseconds> timeLeft = std::nullopt);
    [[deprecated("use AppendViewMessage with SeatedView and SeatedActions")]] [[nodiscard]] String MakeViewMessage(StringView room, int seat, uint64_t version, bool finished, StringView viewJson,
                                                                                                                   StringView actionsJson, Optional<std::chrono::milliseconds> timeLeft = std::nullopt);

    /// The same message from the typed answers of a game: @p view and @p actions are written by their generated `WriteJson` straight into the message, and the
    /// bytes are those of the text overload given the equal compact documents.
    void AppendViewMessage(String& out, StringView room, int seat, uint64_t version, bool finished, const SeatedView& view, const SeatedActions& actions,
                           Optional<std::chrono::milliseconds> timeLeft = std::nullopt);
    [[deprecated("use AppendViewMessage")]] [[nodiscard]] String MakeViewMessage(StringView room, int seat, uint64_t version, bool finished, const SeatedView& view, const SeatedActions& actions,
                                                                                 Optional<std::chrono::milliseconds> timeLeft = std::nullopt);

    /// `rooms {game, rooms:[{room, host, taken, seats, started, options?, turnLimitMs?}], more}`: the answer to `list_rooms`
    void AppendRoomListMessage(String& out, const RoomListMessage& list);
    [[deprecated("use AppendRoomListMessage")]] [[nodiscard]] String MakeRoomListMessage(const RoomListMessage& list);

    /// `error {code, message, ref?}`; @p ref is the type of the message it answers (left out when empty)
    void AppendErrorMessage(String& out, StringView code, StringView message, StringView ref = {});
    [[deprecated("use AppendErrorMessage")]] [[nodiscard]] String MakeErrorMessage(StringView code, StringView message, StringView ref = {});

    /// `left {reason}`: the sender is no longer in the room
    void AppendLeftMessage(String& out, StringView reason);
    [[deprecated("use AppendLeftMessage")]] [[nodiscard]] String MakeLeftMessage(StringView reason);

    /// `pong {}`
    void AppendPongMessage(String& out);
    [[deprecated("use AppendPongMessage")]] [[nodiscard]] String MakePongMessage();

    /// `record {game, number?, data?}`: what the server keeps of the receiver in @p game; for no record only the game. SeatedRecord::data is written as
    /// it is and has to be the text of one object, as a store keeps it
    void AppendRecordMessage(String& out, StringView game, const SeatedRecord& record);
    [[deprecated("use AppendRecordMessage")]] [[nodiscard]] String MakeRecordMessage(StringView game, const SeatedRecord& record);

    /// `account_deleted {}`: the store holds no record of the account any more
    void AppendAccountDeletedMessage(String& out);
    [[deprecated("use AppendAccountDeletedMessage")]] [[nodiscard]] String MakeAccountDeletedMessage();

    // ---- Server to client, read by a client -------------------------------------------------------------------------------------

    /// `joined`, as the client reads it
    struct JoinedMessage {
        String room;
        PlayerId player = 0;
        /// A secret of this player; well-formed (IsWellFormedToken)
        String token;
        int seat = 0;
        bool host = false;
        /// The member is in the room with an account
        bool account = false;
    };

    /// `lobby`, as the client reads it
    using LobbyMessage = LobbySnapshot;

    /// `view`, as the client reads it. @c view and @c actions are the game's own JSON, kept as compact text of one value each (the server's blanks are dropped).
    /// @c view is any value, unchecked; @c actions is an array.
    struct ViewMessage {
        String room;
        int seat = 0;
        uint64_t version = 0;
        bool finished = false;
        String view{kEmptyRoomDocument};
        String actions = "[]";
        /// What this seat had left for its turn when the server wrote the message; nullopt when it named none
        Optional<std::chrono::milliseconds> timeLeft;
    };

    /// `error`
    struct ErrorMessage {
        String code;
        String message;
        /// The type of the message it answers; empty when the server gave none
        String ref;
    };

    /// `left`
    struct LeftMessage {
        String reason;
    };

    /// `pong`
    struct PongMessage {};

    /// `record`, as the client reads it
    struct RecordMessage {
        String game;
        /// `data` is kept as compact text (the server's blanks are dropped); both members empty for no record
        SeatedRecord record;
    };

    /// `account_deleted`
    struct AccountDeletedMessage {};

    /// A message with a good `v` and a `type` this client does not know (a newer server may add some); the client ignores it
    struct UnknownServerMessage {
        String type;
    };

    using ServerMessage = Variant<JoinedMessage, LobbyMessage, ViewMessage, ErrorMessage, LeftMessage, PongMessage, RoomListMessage, UnknownServerMessage, RecordMessage, AccountDeletedMessage>;

    /**
     * @brief Reads one text message of the server (the inverse of the Append*Message writers). Never throws, aborts or asserts.
     *
     * Checks in this order: the size (@p maxBytes), no raw NUL byte, nesting not deeper than kMaxServerJsonDepth, a JSON object, `v` the
     * integer kRoomProtocolVersion, `type` a string, then the fields of that type (the codes: .claude/rules/rooms-protocol.md, "Error codes").
     * Refused are a missing or wrong-typed field, a fractional or out-of-range number, an unknown `phase` or seat `kind`, an `account` of
     * `joined` or of a human seat that is not a boolean (absent is false), a token that is not well formed and more than kMaxLobbySeats
     * seats. In `rooms`: more than kMaxListedRooms entries, a code that NormalizeRoomCode does not keep as it is, `seats` outside
     * 1..kMaxLobbySeats, `taken` outside 0..`seats`, `options` that is not an object of at most kMaxLobbyOptions booleans and integers. So are
     * a `timeLeftMs` of `view` or a `turnLimitMs` of `lobby` or of a `rooms` entry that is not an integer from 0 to kMaxTurnLimit in
     * milliseconds, a `number` of `record` or of a human seat that is not an integer of 64 bits with a sign and a `data` of `record` that is
     * not an object. Members the type does not define are ignored. An unknown `type` is UnknownServerMessage. The `actions` of `view` has to
     * be an array (its `view` is any value, unchecked). A string is copied, never interned into a PoolString.
     */
    [[nodiscard]] std::expected<ServerMessage, ControlError> ParseServerMessage(StringView text, size_t maxBytes = RoomLimits::kMaxServerMessageBytes);

    /// The same over a tape of the caller's (see the overload of ParseClientMessage)
    [[nodiscard]] std::expected<ServerMessage, ControlError> ParseServerMessage(JsonTape& tape, StringView text, size_t maxBytes = RoomLimits::kMaxServerMessageBytes);

    /// The `type` of a parsed server message (for the log)
    [[deprecated("unused by the engine, removed in the next major release")]] [[nodiscard]] StringView GetServerMessageType(const ServerMessage& message);

}  // namespace BECore
