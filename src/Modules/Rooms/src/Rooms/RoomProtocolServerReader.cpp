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
        using RoomProtocolRead::RequireInt;
        using RoomProtocolRead::RequireString;
        using RoomProtocolRead::TapeMessage;

        [[nodiscard]] Optional<RoomPhase> ParsePhaseName(StringView name) {
            for (const RoomPhase phase : {RoomPhase::Lobby, RoomPhase::Playing, RoomPhase::Finished}) {
                if (GetPhaseName(phase) == name) {
                    return phase;
                }
            }
            return std::nullopt;
        }

        [[nodiscard]] Optional<SeatKind> ParseSeatKindName(StringView name) {
            for (const SeatKind kind : {SeatKind::Human, SeatKind::Computer, SeatKind::Empty}) {
                if (GetSeatKindName(kind) == name) {
                    return kind;
                }
            }
            return std::nullopt;
        }

        [[nodiscard]] std::expected<bool, ControlError> RequireBool(JsonView root, StringView key) {
            const auto value = GetParamBool(root, key);
            if (!value) {
                return BadMessage(Format("'{}' must be a boolean", key));
            }
            return *value;
        }

        /// The `account` of `joined` and of a human seat: absent is false
        [[nodiscard]] std::expected<bool, ControlError> ReadAccountFlag(JsonView object) {
            if (!FindParam(object, "account")) {
                return false;
            }
            return RequireBool(object, "account");
        }

        /// The `number` of `record` and of a human seat: nothing when absent
        [[nodiscard]] std::expected<Optional<int64_t>, ControlError> ReadRecordNumber(JsonView object) {
            if (!FindParam(object, "number")) {
                return Optional<int64_t>();
            }
            const auto value = GetParamInt(object, "number");
            if (!value) {
                return BadMessage("'number' must be an integer of 64 bits");
            }
            return Optional<int64_t>(*value);
        }

        [[nodiscard]] std::expected<LobbySeat, ControlError> ParseLobbySeat(JsonView entry) {
            if (!entry.IsObject()) {
                return BadMessage("a seat of 'seats' must be an object");
            }
            LobbySeat seat;
            const auto index = RequireInt(entry, "seat", 0, std::numeric_limits<int>::max());
            if (!index) {
                return std::unexpected(index.error());
            }
            seat.seat = static_cast<int>(*index);
            const auto kindName = RequireString(entry, "kind");
            if (!kindName) {
                return std::unexpected(kindName.error());
            }
            const auto kind = ParseSeatKindName(*kindName);
            if (!kind) {
                return BadMessage("a seat has an unknown 'kind'");
            }
            seat.kind = *kind;
            if (seat.kind == SeatKind::Human) {
                auto name = RequireString(entry, "name");
                if (!name) {
                    return std::unexpected(name.error());
                }
                const auto connected = RequireBool(entry, "connected");
                if (!connected) {
                    return std::unexpected(connected.error());
                }
                seat.name = std::move(*name);
                seat.connected = *connected;
                const auto account = ReadAccountFlag(entry);
                if (!account) {
                    return std::unexpected(account.error());
                }
                seat.account = *account;
                const auto number = ReadRecordNumber(entry);
                if (!number) {
                    return std::unexpected(number.error());
                }
                seat.number = *number;
            }
            return seat;
        }

        [[nodiscard]] std::expected<ServerMessage, ControlError> ParseJoined(JsonView root) {
            JoinedMessage message;
            auto room = RequireString(root, "room");
            if (!room) {
                return std::unexpected(room.error());
            }
            message.room = std::move(*room);
            const auto player = RequireInt(root, "player", 0, std::numeric_limits<PlayerId>::max());
            if (!player) {
                return std::unexpected(player.error());
            }
            message.player = static_cast<PlayerId>(*player);
            auto token = RequireString(root, "token");
            if (!token) {
                return std::unexpected(token.error());
            }
            if (!IsWellFormedToken(*token)) {
                return BadMessage("'token' is not a token");
            }
            message.token = std::move(*token);
            const auto seat = RequireInt(root, "seat", 0, std::numeric_limits<int>::max());
            if (!seat) {
                return std::unexpected(seat.error());
            }
            message.seat = static_cast<int>(*seat);
            const auto host = RequireBool(root, "host");
            if (!host) {
                return std::unexpected(host.error());
            }
            message.host = *host;
            const auto account = ReadAccountFlag(root);
            if (!account) {
                return std::unexpected(account.error());
            }
            message.account = *account;
            return ServerMessage(std::move(message));
        }

        [[nodiscard]] std::expected<ServerMessage, ControlError> ParseLobby(JsonView root) {
            LobbyMessage message;
            auto room = RequireString(root, "room");
            if (!room) {
                return std::unexpected(room.error());
            }
            message.room = std::move(*room);
            auto game = RequireString(root, "game");
            if (!game) {
                return std::unexpected(game.error());
            }
            message.game = std::move(*game);
            const auto phaseName = RequireString(root, "phase");
            if (!phaseName) {
                return std::unexpected(phaseName.error());
            }
            const auto phase = ParsePhaseName(*phaseName);
            if (!phase) {
                return BadMessage("'phase' is unknown");
            }
            message.phase = *phase;
            const auto host = RequireInt(root, "host", -1, std::numeric_limits<int>::max());
            if (!host) {
                return std::unexpected(host.error());
            }
            message.hostSeat = static_cast<int>(*host);
            const Optional<JsonView> seats = FindParam(root, "seats");
            if (!seats || !seats->IsArray() || seats->Size() > RoomLimits::kMaxLobbySeats) {
                return BadMessage(Format("'seats' must be an array of at most {} seats", RoomLimits::kMaxLobbySeats));
            }
            message.seats.reserve(seats->Size());
            for (const JsonView entry : seats->Items()) {
                auto seat = ParseLobbySeat(entry);
                if (!seat) {
                    return std::unexpected(seat.error());
                }
                message.seats.push_back(std::move(*seat));
            }
            if (const Optional<JsonView> options = FindParam(root, "options")) {
                if (!options->IsObject() || options->Size() > RoomLimits::kMaxLobbyOptions) {
                    return BadMessage(Format("'options' must be an object of at most {} members", RoomLimits::kMaxLobbyOptions));
                }
                // What a reader keeps of a `lobby`: the booleans and integers (the other members are left out, not refused)
                Vector<PublicOptionRef> kept;
                for (const JsonMember member : options->Members()) {
                    if (IsPublicOptionValue(member.value)) {
                        PublicOptionRef& option = kept.emplace_back();
                        member.key.ReadText(option.key);
                        option.value = member.value;
                    }
                }
                AppendPublicOptions(message.options, kept);
            }
            const auto turnLimit = ReadTurnMilliseconds(root, "turnLimitMs");
            if (!turnLimit) {
                return std::unexpected(turnLimit.error());
            }
            message.turnLimit = turnLimit->value_or(std::chrono::milliseconds::zero());
            return ServerMessage(std::move(message));
        }

        [[nodiscard]] std::expected<RoomListing, ControlError> ParseRoomListing(JsonView entry) {
            if (!entry.IsObject()) {
                return BadMessage("an entry of 'rooms' must be an object");
            }
            RoomListing listing;
            auto room = RequireString(entry, "room");
            if (!room) {
                return std::unexpected(room.error());
            }
            if (NormalizeRoomCode(*room) != Optional<String>(*room)) {
                return BadMessage("a room of 'rooms' has no well-formed code");
            }
            listing.room = std::move(*room);
            auto host = RequireString(entry, "host");
            if (!host) {
                return std::unexpected(host.error());
            }
            listing.host = std::move(*host);
            const auto seats = RequireInt(entry, "seats", 1, static_cast<int64_t>(RoomLimits::kMaxLobbySeats));
            if (!seats) {
                return std::unexpected(seats.error());
            }
            listing.seats = static_cast<int>(*seats);
            const auto taken = RequireInt(entry, "taken", 0, *seats);
            if (!taken) {
                return std::unexpected(taken.error());
            }
            listing.taken = static_cast<int>(*taken);
            const auto started = RequireBool(entry, "started");
            if (!started) {
                return std::unexpected(started.error());
            }
            listing.started = *started;
            if (const Optional<JsonView> options = FindParam(entry, "options")) {
                if (!options->IsObject() || options->Size() > RoomLimits::kMaxLobbyOptions) {
                    return BadMessage(Format("'options' must be an object of at most {} members", RoomLimits::kMaxLobbyOptions));
                }
                Vector<PublicOptionRef> kept;
                for (const JsonMember member : options->Members()) {
                    if (!IsPublicOptionValue(member.value)) {
                        return BadMessage("'options' may hold only booleans and integers");
                    }
                    PublicOptionRef& option = kept.emplace_back();
                    member.key.ReadText(option.key);
                    option.value = member.value;
                }
                AppendPublicOptions(listing.options, kept);
            }
            const auto turnLimit = ReadTurnMilliseconds(entry, "turnLimitMs");
            if (!turnLimit) {
                return std::unexpected(turnLimit.error());
            }
            listing.turnLimit = turnLimit->value_or(std::chrono::milliseconds::zero());
            return listing;
        }

        [[nodiscard]] std::expected<ServerMessage, ControlError> ParseRoomList(JsonView root) {
            RoomListMessage message;
            auto game = RequireString(root, "game");
            if (!game) {
                return std::unexpected(game.error());
            }
            message.game = std::move(*game);
            const auto more = RequireBool(root, "more");
            if (!more) {
                return std::unexpected(more.error());
            }
            message.more = *more;
            const Optional<JsonView> rooms = FindParam(root, "rooms");
            if (!rooms || !rooms->IsArray() || rooms->Size() > RoomLimits::kMaxListedRooms) {
                return BadMessage(Format("'rooms' must be an array of at most {} rooms", RoomLimits::kMaxListedRooms));
            }
            message.rooms.reserve(rooms->Size());
            for (const JsonView entry : rooms->Items()) {
                auto listing = ParseRoomListing(entry);
                if (!listing) {
                    return std::unexpected(listing.error());
                }
                message.rooms.push_back(std::move(*listing));
            }
            return ServerMessage(std::move(message));
        }

        [[nodiscard]] std::expected<ServerMessage, ControlError> ParseView(JsonView root) {
            ViewMessage message;
            auto room = RequireString(root, "room");
            if (!room) {
                return std::unexpected(room.error());
            }
            message.room = std::move(*room);
            const auto seat = RequireInt(root, "seat", 0, std::numeric_limits<int>::max());
            if (!seat) {
                return std::unexpected(seat.error());
            }
            message.seat = static_cast<int>(*seat);
            const auto version = RequireInt(root, "version", 0, std::numeric_limits<int64_t>::max());
            if (!version) {
                return std::unexpected(version.error());
            }
            message.version = static_cast<uint64_t>(*version);
            const auto finished = RequireBool(root, "finished");
            if (!finished) {
                return std::unexpected(finished.error());
            }
            message.finished = *finished;
            const Optional<JsonView> view = FindParam(root, "view");
            const Optional<JsonView> actions = FindParam(root, "actions");
            if (!view || !actions) {
                return BadMessage("'view' and 'actions' must be there");
            }
            if (!actions->IsArray()) {
                return BadMessage("'actions' has to be an array");
            }
            message.view = JsonCompactText(*view);
            message.actions = JsonCompactText(*actions);
            const auto timeLeft = ReadTurnMilliseconds(root, "timeLeftMs");
            if (!timeLeft) {
                return std::unexpected(timeLeft.error());
            }
            message.timeLeft = *timeLeft;
            return ServerMessage(std::move(message));
        }

        [[nodiscard]] std::expected<ServerMessage, ControlError> ParseError(JsonView root) {
            ErrorMessage message;
            auto code = RequireString(root, "code");
            if (!code) {
                return std::unexpected(code.error());
            }
            message.code = std::move(*code);
            auto text = RequireString(root, "message");
            if (!text) {
                return std::unexpected(text.error());
            }
            message.message = std::move(*text);
            if (FindParam(root, "ref")) {
                auto ref = RequireString(root, "ref");
                if (!ref) {
                    return std::unexpected(ref.error());
                }
                message.ref = std::move(*ref);
            }
            return ServerMessage(std::move(message));
        }

        [[nodiscard]] std::expected<ServerMessage, ControlError> ParseRecord(JsonView root) {
            RecordMessage message;
            auto game = RequireString(root, "game");
            if (!game) {
                return std::unexpected(game.error());
            }
            message.game = std::move(*game);
            const auto number = ReadRecordNumber(root);
            if (!number) {
                return std::unexpected(number.error());
            }
            message.record.number = *number;
            if (const Optional<JsonView> data = FindParam(root, "data")) {
                if (!data->IsObject()) {
                    return BadMessage("'data' must be an object");
                }
                message.record.data = JsonCompactText(*data);
            }
            return ServerMessage(std::move(message));
        }

        [[nodiscard]] std::expected<ServerMessage, ControlError> ParseLeft(JsonView root) {
            auto reason = RequireString(root, "reason");
            if (!reason) {
                return std::unexpected(reason.error());
            }
            return ServerMessage(LeftMessage{std::move(*reason)});
        }

    }  // namespace

    std::expected<ServerMessage, ControlError> ParseServerMessage(StringView text, size_t maxBytes) {
        JsonTape tape;
        return ParseServerMessage(tape, text, maxBytes);
    }

    std::expected<ServerMessage, ControlError> ParseServerMessage(JsonTape& tape, StringView text, size_t maxBytes) {
        const auto parsed = TapeMessage(tape, text, maxBytes, RoomLimits::kMaxServerJsonDepth);
        if (!parsed) {
            return std::unexpected(parsed.error());
        }
        const JsonView root = *parsed;
        const auto version = GetParamInt(root, "v");
        if (!version) {
            return BadMessage("'v' must be an integer");
        }
        if (*version != kRoomProtocolVersion) {
            return Fail(RoomErrors::kUnsupportedVersion, Format("this client speaks protocol version {}", kRoomProtocolVersion));
        }
        const Optional<JsonView> type = FindParam(root, "type");
        if (!type || !type->IsString()) {
            return BadMessage("'type' must be a string");
        }
        if (type->TextEquals(RoomMessageTypes::kJoined)) {
            return ParseJoined(root);
        }
        if (type->TextEquals(RoomMessageTypes::kLobby)) {
            return ParseLobby(root);
        }
        if (type->TextEquals(RoomMessageTypes::kView)) {
            return ParseView(root);
        }
        if (type->TextEquals(RoomMessageTypes::kError)) {
            return ParseError(root);
        }
        if (type->TextEquals(RoomMessageTypes::kLeft)) {
            return ParseLeft(root);
        }
        if (type->TextEquals(RoomMessageTypes::kPong)) {
            return ServerMessage(PongMessage{});
        }
        if (type->TextEquals(RoomMessageTypes::kRooms)) {
            return ParseRoomList(root);
        }
        if (type->TextEquals(RoomMessageTypes::kRecord)) {
            return ParseRecord(root);
        }
        if (type->TextEquals(RoomMessageTypes::kAccountDeleted)) {
            return ServerMessage(AccountDeletedMessage{});
        }
        UnknownServerMessage unknown;
        type->ReadText(unknown.type);
        return ServerMessage(std::move(unknown));
    }

    StringView GetServerMessageType(const ServerMessage& message) {
        return std::visit(Overload{
                              [](const JoinedMessage&) { return RoomMessageTypes::kJoined; },
                              [](const LobbyMessage&) { return RoomMessageTypes::kLobby; },
                              [](const ViewMessage&) { return RoomMessageTypes::kView; },
                              [](const ErrorMessage&) { return RoomMessageTypes::kError; },
                              [](const LeftMessage&) { return RoomMessageTypes::kLeft; },
                              [](const PongMessage&) { return RoomMessageTypes::kPong; },
                              [](const RoomListMessage&) { return RoomMessageTypes::kRooms; },
                              [](const UnknownServerMessage& m) { return StringView(m.type); },
                              [](const RecordMessage&) { return RoomMessageTypes::kRecord; },
                              [](const AccountDeletedMessage&) { return RoomMessageTypes::kAccountDeleted; },
                          },
                          message);
    }

}  // namespace BECore
