#pragma once

#include <Games/ISeatedGame.h>

namespace BECore {

    /// Error codes of the room protocol (the `code` of an `error` message). They are part of the protocol: clients match on them.
    /// The errors of the game itself (`illegal_action`, `not_your_turn`, `invalid_seat`) are passed on as the game gave them.
    namespace RoomErrors {
        /// Not JSON, not an object, a missing or wrong-typed field, an unknown message type
        inline constexpr StringView kBadMessage = "bad_message";
        /// `v` is not the version of the protocol the server speaks
        inline constexpr StringView kUnsupportedVersion = "unsupported_version";
        inline constexpr StringView kMessageTooLarge = "message_too_large";
        inline constexpr StringView kRateLimited = "rate_limited";
        inline constexpr StringView kUnknownGame = "unknown_game";
        /// No room has this code (also a code that could not be a code)
        inline constexpr StringView kUnknownRoom = "unknown_room";
        inline constexpr StringView kRoomFull = "room_full";
        inline constexpr StringView kNotInRoom = "not_in_room";
        inline constexpr StringView kAlreadyInRoom = "already_in_room";
        inline constexpr StringView kNotHost = "not_host";
        /// The room has started: only a member can return to it, by token
        inline constexpr StringView kGameStarted = "game_started";
        inline constexpr StringView kNotStarted = "not_started";
        inline constexpr StringView kSeatTaken = "seat_taken";
        inline constexpr StringView kInvalidSeat = SeatedGameErrors::kInvalidSeat;
        /// `action.version` is not the version of the game now; the current `view` is sent again
        inline constexpr StringView kStaleAction = "stale_action";
        inline constexpr StringView kIllegalAction = GameControlErrors::kIllegalAction;
        inline constexpr StringView kNotYourTurn = SeatedGameErrors::kNotYourTurn;
        inline constexpr StringView kBadName = "bad_name";
        /// The token is not one a room hands out, or no member of the room has it
        inline constexpr StringView kBadToken = "bad_token";
        inline constexpr StringView kTooManyRooms = "too_many_rooms";
        /// The ticket is not one this server takes: its form, its signature or what it says (.claude/rules/rooms-accounts.md)
        inline constexpr StringView kBadTicket = "bad_ticket";
        inline constexpr StringView kTicketExpired = "ticket_expired";
        /// The ticket has admitted somebody already
        inline constexpr StringView kTicketUsed = "ticket_used";
        /// The account holds a seat of the room already
        inline constexpr StringView kAccountInRoom = "account_in_room";
        /// The server keeps no records at all, or the game has no record rule (.claude/rules/rooms-records.md)
        inline constexpr StringView kNoRecords = "no_records";
        /// `get_record` without a ticket from a connection whose seat has no account
        inline constexpr StringView kNoAccount = "no_account";
        /// The records cannot be read or written now: worth another try later
        inline constexpr StringView kStorageUnavailable = "storage_unavailable";
        /// `create_room` asks for a turn limit that the server does not let a host have
        inline constexpr StringView kTurnLimitRefused = "turn_limit_refused";
        inline constexpr StringView kInternalError = "internal_error";
    }  // namespace RoomErrors

    /// Why the hub ended a connection or sent a player out of a room. They are part of the protocol: the close reason on the wire, the `reason` of `left`
    namespace RoomCloseReasons {
        inline constexpr StringView kLeft = "left";
        /// Another device took the seat
        inline constexpr StringView kReplaced = "replaced";
        inline constexpr StringView kRoomClosed = "room_closed";
        inline constexpr StringView kRoomFinished = "room_finished";
        inline constexpr StringView kLobbyTimeout = "lobby_timeout";
        /// The client broke its limits (close code 1008): trying again would be the same abuse
        inline constexpr StringView kRateLimited = RoomErrors::kRateLimited;
        inline constexpr StringView kTooManyFailedJoins = "too_many_failed_joins";
        /// The server has no room for the connection (close code 1013)
        inline constexpr StringView kServerFull = "server_full";
        /// A connection that stayed out of every room for too long
        inline constexpr StringView kIdle = "idle";
    }  // namespace RoomCloseReasons

}  // namespace BECore
