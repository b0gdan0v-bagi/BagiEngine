#include <BECore/Control/ControlParams.h>
#include <BECore/Control/JsonViewOps.h>
#include <Rooms/RoomCode.h>
#include <Rooms/RoomErrors.h>
#include <Rooms/RoomProtocol.h>
#include <Rooms/RoomProtocolRead.h>

namespace BECore {

    namespace {

        using RoomProtocolRead::BadMessage;
        using RoomProtocolRead::Fail;
        using RoomProtocolRead::ReadTurnMilliseconds;
        using RoomProtocolRead::RequireString;
        using RoomProtocolRead::TapeMessage;

        [[nodiscard]] std::expected<String, ControlError> RequireName(JsonView root) {
            auto raw = GetParamString(root, "name");
            if (!raw) {
                return BadMessage("'name' must be a string");
            }
            auto name = SanitizePlayerName(*raw);
            if (!name) {
                return Fail(RoomErrors::kBadName, Format("'name' must be {} to {} bytes of printable text", RoomLimits::kMinNameBytes, RoomLimits::kMaxNameBytes));
            }
            return std::move(*name);
        }

        /// The `game` member of `create_room` and `list_rooms`: a string of 1 to kMaxGameNameBytes bytes
        [[nodiscard]] std::expected<String, ControlError> RequireGameName(JsonView root) {
            auto game = RequireString(root, "game");
            if (!game) {
                return std::unexpected(game.error());
            }
            if (game->empty() || game->size() > RoomLimits::kMaxGameNameBytes) {
                return BadMessage(Format("'game' must be 1 to {} bytes", RoomLimits::kMaxGameNameBytes));
            }
            return std::move(*game);
        }

        /// The `ticket` of a new member: empty when absent, else a string of 1 to RoomLimits::kMaxTicketBytes bytes. What it says is the hub's to judge
        [[nodiscard]] std::expected<String, ControlError> ReadTicket(JsonView root) {
            if (!FindParam(root, "ticket")) {
                return String();
            }
            auto ticket = GetParamString(root, "ticket");
            if (!ticket || ticket->empty() || ticket->size() > RoomLimits::kMaxTicketBytes) {
                return BadMessage(Format("'ticket' must be a string of 1 to {} bytes", RoomLimits::kMaxTicketBytes));
            }
            return std::move(*ticket);
        }

        [[nodiscard]] std::expected<ClientMessage, ControlError> ParseCreateRoom(JsonView root) {
            auto game = RequireGameName(root);
            if (!game) {
                return std::unexpected(game.error());
            }
            auto name = RequireName(root);
            if (!name) {
                return std::unexpected(name.error());
            }
            CreateRoomMessage message;
            message.game = std::move(*game);
            message.name = std::move(*name);
            if (const Optional<JsonView> options = FindParam(root, "options")) {
                if (!options->IsObject()) {
                    return BadMessage("'options' must be an object");
                }
                message.options = JsonCompactText(*options);
            } else {
                message.options = kEmptyRoomDocument;
            }
            if (const Optional<JsonView> isPublic = FindParam(root, "public")) {
                if (!isPublic->IsBool()) {
                    return BadMessage("'public' must be a boolean");
                }
                message.isPublic = isPublic->AsBool().value_or(false);
            }
            const auto turnLimit = ReadTurnMilliseconds(root, "turnLimitMs");
            if (!turnLimit) {
                return std::unexpected(turnLimit.error());
            }
            message.turnLimit = *turnLimit;
            auto ticket = ReadTicket(root);
            if (!ticket) {
                return std::unexpected(ticket.error());
            }
            message.ticket = std::move(*ticket);
            return ClientMessage(std::move(message));
        }

        [[nodiscard]] std::expected<ClientMessage, ControlError> ParseListRooms(JsonView root) {
            auto game = RequireGameName(root);
            if (!game) {
                return std::unexpected(game.error());
            }
            return ClientMessage(ListRoomsMessage{std::move(*game)});
        }

        [[nodiscard]] std::expected<ClientMessage, ControlError> ParseGetRecord(JsonView root) {
            auto game = RequireGameName(root);
            if (!game) {
                return std::unexpected(game.error());
            }
            auto ticket = ReadTicket(root);
            if (!ticket) {
                return std::unexpected(ticket.error());
            }
            return ClientMessage(GetRecordMessage{std::move(*game), std::move(*ticket)});
        }

        [[nodiscard]] std::expected<ClientMessage, ControlError> ParseDeleteAccount(JsonView root) {
            auto ticket = ReadTicket(root);
            if (!ticket) {
                return std::unexpected(ticket.error());
            }
            if (ticket->empty()) {
                return BadMessage("'delete_account' needs a 'ticket'");
            }
            return ClientMessage(DeleteAccountMessage{std::move(*ticket)});
        }

        [[nodiscard]] std::expected<ClientMessage, ControlError> ParseJoinRoom(JsonView root) {
            auto rawCode = RequireString(root, "code");
            if (!rawCode) {
                return std::unexpected(rawCode.error());
            }
            const bool hasName = FindParam(root, "name").has_value();
            const bool hasToken = FindParam(root, "token").has_value();
            if (hasName == hasToken) {
                return BadMessage("'join_room' needs exactly one of 'name' and 'token'");
            }
            JoinRoomMessage message;
            if (hasName) {
                auto name = RequireName(root);
                if (!name) {
                    return std::unexpected(name.error());
                }
                message.name = std::move(*name);
                auto ticket = ReadTicket(root);
                if (!ticket) {
                    return std::unexpected(ticket.error());
                }
                message.ticket = std::move(*ticket);
            } else {
                auto token = RequireString(root, "token");
                if (!token) {
                    return std::unexpected(token.error());
                }
                if (!IsWellFormedToken(*token)) {
                    return Fail(RoomErrors::kBadToken, "'token' is not a token");
                }
                message.token = std::move(*token);
            }
            auto code = NormalizeRoomCode(*rawCode);
            if (!code) {
                return Fail(RoomErrors::kUnknownRoom, "no room has this code");
            }
            message.code = std::move(*code);
            return ClientMessage(std::move(message));
        }

        [[nodiscard]] std::expected<ClientMessage, ControlError> ParseChooseSeat(JsonView root) {
            const auto seat = GetParamInt(root, "seat");
            if (!seat) {
                return BadMessage("'seat' must be an integer");
            }
            return ClientMessage(ChooseSeatMessage{*seat});
        }

        [[nodiscard]] std::expected<ClientMessage, ControlError> ParseAction(JsonView root) {
            const auto version = GetParamInt(root, "version");
            if (!version || *version < 0) {
                return BadMessage("'version' must be a non-negative integer");
            }
            const Optional<JsonView> action = FindParam(root, "action");
            if (!action || !action->IsObject()) {
                return BadMessage("'action' must be an object");
            }
            ActionMessage message;
            message.version = static_cast<uint64_t>(*version);
            message.action = JsonCompactText(*action);
            return ClientMessage(std::move(message));
        }

    }  // namespace

    std::expected<ClientMessage, ControlError> ParseClientMessage(StringView text, size_t maxBytes) {
        JsonTape tape;
        return ParseClientMessage(tape, text, maxBytes);
    }

    std::expected<ClientMessage, ControlError> ParseClientMessage(JsonTape& tape, StringView text, size_t maxBytes) {
        const auto parsed = TapeMessage(tape, text, maxBytes, RoomLimits::kMaxClientJsonDepth);
        if (!parsed) {
            return std::unexpected(parsed.error());
        }
        const JsonView root = *parsed;
        const auto version = GetParamInt(root, "v");
        if (!version) {
            return BadMessage("'v' must be an integer");
        }
        if (*version != kRoomProtocolVersion) {
            return Fail(RoomErrors::kUnsupportedVersion, Format("the server speaks protocol version {}", kRoomProtocolVersion));
        }
        const Optional<JsonView> type = FindParam(root, "type");
        if (!type || !type->IsString()) {
            return BadMessage("'type' must be a string");
        }
        if (type->TextEquals(RoomMessageTypes::kCreateRoom)) {
            return ParseCreateRoom(root);
        }
        if (type->TextEquals(RoomMessageTypes::kJoinRoom)) {
            return ParseJoinRoom(root);
        }
        if (type->TextEquals(RoomMessageTypes::kChooseSeat)) {
            return ParseChooseSeat(root);
        }
        if (type->TextEquals(RoomMessageTypes::kStart)) {
            return ClientMessage(StartMessage{});
        }
        if (type->TextEquals(RoomMessageTypes::kAction)) {
            return ParseAction(root);
        }
        if (type->TextEquals(RoomMessageTypes::kLeave)) {
            return ClientMessage(LeaveMessage{});
        }
        if (type->TextEquals(RoomMessageTypes::kPing)) {
            return ClientMessage(PingMessage{});
        }
        if (type->TextEquals(RoomMessageTypes::kListRooms)) {
            return ParseListRooms(root);
        }
        if (type->TextEquals(RoomMessageTypes::kGetRecord)) {
            return ParseGetRecord(root);
        }
        if (type->TextEquals(RoomMessageTypes::kDeleteAccount)) {
            return ParseDeleteAccount(root);
        }
        return BadMessage("unknown message type");
    }

    StringView GetClientMessageType(const ClientMessage& message) {
        return std::visit(Overload{
                              [](const CreateRoomMessage&) { return RoomMessageTypes::kCreateRoom; },
                              [](const JoinRoomMessage&) { return RoomMessageTypes::kJoinRoom; },
                              [](const ChooseSeatMessage&) { return RoomMessageTypes::kChooseSeat; },
                              [](const StartMessage&) { return RoomMessageTypes::kStart; },
                              [](const ActionMessage&) { return RoomMessageTypes::kAction; },
                              [](const LeaveMessage&) { return RoomMessageTypes::kLeave; },
                              [](const PingMessage&) { return RoomMessageTypes::kPing; },
                              [](const ListRoomsMessage&) { return RoomMessageTypes::kListRooms; },
                              [](const GetRecordMessage&) { return RoomMessageTypes::kGetRecord; },
                              [](const DeleteAccountMessage&) { return RoomMessageTypes::kDeleteAccount; },
                          },
                          message);
    }

}  // namespace BECore
