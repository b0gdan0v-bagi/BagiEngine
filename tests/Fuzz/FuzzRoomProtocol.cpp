#include <BECore/Rooms/RoomMessageText.h>
#include <Fuzz/FuzzChecks.h>
#include <Fuzz/FuzzRoomInput.h>
#include <Fuzz/FuzzTargets.h>
#include <Rooms/RoomCode.h>
#include <Rooms/RoomErrors.h>
#include <Rooms/RoomProtocol.h>

namespace BECore::Fuzz {

    namespace {

        using RoomProtocolInput::kMessageLimits;
        using RoomProtocolInput::kServerBit;

        /// The codes a refusal of a client message may carry (the ones ParseClientMessage documents)
        bool IsClientRefusalCode(StringView code) {
            return code == RoomErrors::kBadMessage || code == RoomErrors::kUnsupportedVersion || code == RoomErrors::kMessageTooLarge || code == RoomErrors::kBadName ||
                   code == RoomErrors::kUnknownRoom || code == RoomErrors::kBadToken;
        }

        bool IsTurnLimit(std::chrono::milliseconds limit) {
            return limit >= std::chrono::milliseconds::zero() && limit <= RoomLimits::kMaxTurnLimit;
        }

        bool IsServerRefusalCode(StringView code) {
            return code == RoomErrors::kBadMessage || code == RoomErrors::kUnsupportedVersion || code == RoomErrors::kMessageTooLarge;
        }

        /// A refusal reaches a log and a reply: a message of printable ASCII, not empty, not long
        bool IsTidyRefusal(const ControlError& error, bool (*isKnownCode)(StringView)) {
            return isKnownCode(error.code) && IsTidyMessage(error.message);
        }

        // ---- Strict UTF-8, from the ranges of the Unicode standard (Table 3-7), not the code under test ------------------------------

        /// The length of the well-formed character at @p pos, or 0
        size_t Utf8Length(StringView text, size_t pos) {
            const auto at = [&](size_t index) -> int { return index < text.size() ? static_cast<unsigned char>(text[index]) : -1; };
            const auto in = [](int value, int low, int high) { return value >= low && value <= high; };
            const int b0 = at(pos);
            if (in(b0, 0x00, 0x7F)) {
                return 1;
            }
            if (in(b0, 0xC2, 0xDF)) {
                return in(at(pos + 1), 0x80, 0xBF) ? 2 : 0;
            }
            if (in(b0, 0xE0, 0xEF)) {
                const int low = b0 == 0xE0 ? 0xA0 : 0x80;
                const int high = b0 == 0xED ? 0x9F : 0xBF;
                return in(at(pos + 1), low, high) && in(at(pos + 2), 0x80, 0xBF) ? 3 : 0;
            }
            if (in(b0, 0xF0, 0xF4)) {
                const int low = b0 == 0xF0 ? 0x90 : 0x80;
                const int high = b0 == 0xF4 ? 0x8F : 0xBF;
                return in(at(pos + 1), low, high) && in(at(pos + 2), 0x80, 0xBF) && in(at(pos + 3), 0x80, 0xBF) ? 4 : 0;
            }
            return 0;
        }

        bool IsValidUtf8WithoutControls(StringView text) {
            for (size_t pos = 0; pos < text.size();) {
                const size_t length = Utf8Length(text, pos);
                if (length == 0) {
                    return false;
                }
                const auto byteAt = [&](size_t index) { return static_cast<unsigned char>(text[pos + index]); };
                const bool isC0OrDelete = length == 1 && (byteAt(0) < 0x20 || byteAt(0) == 0x7F);
                const bool isC1 = length == 2 && byteAt(0) == 0xC2 && byteAt(1) >= 0x80 && byteAt(1) <= 0x9F;
                if (isC0OrDelete || isC1) {
                    return false;
                }
                pos += length;
            }
            return true;
        }

        // ---- Client messages ------------------------------------------------------------------------------------------------------------

        bool Same(const CreateRoomMessage& a, const CreateRoomMessage& b) {
            return a.game == b.game && a.name == b.name && a.options == b.options && a.isPublic == b.isPublic && a.turnLimit == b.turnLimit && a.ticket == b.ticket;
        }
        bool Same(const JoinRoomMessage& a, const JoinRoomMessage& b) {
            return a.code == b.code && a.name == b.name && a.token == b.token && a.ticket == b.ticket;
        }
        bool Same(const ChooseSeatMessage& a, const ChooseSeatMessage& b) {
            return a.seat == b.seat;
        }
        bool Same(const ActionMessage& a, const ActionMessage& b) {
            return a.version == b.version && a.action == b.action;
        }
        bool Same(const StartMessage&, const StartMessage&) {
            return true;
        }
        bool Same(const LeaveMessage&, const LeaveMessage&) {
            return true;
        }
        bool Same(const PingMessage&, const PingMessage&) {
            return true;
        }
        bool Same(const ListRoomsMessage& a, const ListRoomsMessage& b) {
            return a.game == b.game;
        }
        bool Same(const GetRecordMessage& a, const GetRecordMessage& b) {
            return a.game == b.game && a.ticket == b.ticket;
        }
        bool Same(const DeleteAccountMessage& a, const DeleteAccountMessage& b) {
            return a.ticket == b.ticket;
        }

        bool SameClientMessage(const ClientMessage& a, const ClientMessage& b) {
            return std::visit(
                [&b](const auto& left) {
                    const auto* right = std::get_if<std::decay_t<decltype(left)>>(&b);
                    return right != nullptr && Same(left, *right);
                },
                a);
        }

        /// What a message keeps of a game's document: the compact text of one object
        bool IsObjectText(const String& text) {
            JsonTape tape;
            return tape.Parse(text).has_value() && JsonView(tape, 0).IsObject();
        }

        /// One tape for the whole run of inputs, as a connection's handler keeps it: its answers must be those of a fresh tape
        JsonTape& SharedTape() {
            thread_local JsonTape tape;
            return tape;
        }

        bool SameRefusal(const ControlError& a, const ControlError& b) {
            return a.code == b.code && a.message == b.message;
        }

        void CheckClientMessage(StringView text, size_t maxBytes) {
            const auto parsed = ParseClientMessage(text, maxBytes);
            const auto shared = ParseClientMessage(SharedTape(), text, maxBytes);
            FUZZ_CHECK(shared.has_value() == parsed.has_value());
            if (!parsed.has_value()) {
                FUZZ_CHECK(SameRefusal(shared.error(), parsed.error()));
            } else {
                FUZZ_CHECK(SameClientMessage(*shared, *parsed));
            }
            if (!parsed.has_value()) {
                FUZZ_CHECK(IsTidyRefusal(parsed.error(), &IsClientRefusalCode));
                FUZZ_CHECK((text.size() > maxBytes) == (parsed.error().code == RoomErrors::kMessageTooLarge));
                return;
            }
            FUZZ_CHECK(text.size() <= maxBytes);
            FUZZ_CHECK(!Tests::ClientTypeOf(*parsed).empty());

            // The text a client sends for it reads back as the same message (the limit is lifted: the compact form is never longer, but the limit is not what is tested here)
            const String serialized = SerializeClientMessage(*parsed);
            const auto again = ParseClientMessage(serialized, std::max(maxBytes, serialized.size()));
            FUZZ_CHECK(again.has_value());
            FUZZ_CHECK(SameClientMessage(*parsed, *again));
            FUZZ_CHECK(SerializeClientMessage(*again) == serialized);

            // What the server stores about a sender is clean: a name the sanitizer would keep as it is, a code and a token of the right shape
            if (const auto* create = std::get_if<CreateRoomMessage>(&*parsed)) {
                FUZZ_CHECK(!create->game.empty() && create->game.size() <= RoomLimits::kMaxGameNameBytes);
                FUZZ_CHECK(SanitizePlayerName(create->name) == Optional<String>(create->name));
                FUZZ_CHECK(IsObjectText(create->options));
                FUZZ_CHECK(!create->turnLimit || IsTurnLimit(*create->turnLimit));
                FUZZ_CHECK(create->ticket.size() <= RoomLimits::kMaxTicketBytes);
            } else if (const auto* join = std::get_if<JoinRoomMessage>(&*parsed)) {
                FUZZ_CHECK(join->code.size() == RoomLimits::kRoomCodeLength);
                FUZZ_CHECK(join->name.empty() != join->token.empty());
                FUZZ_CHECK(join->token.empty() || join->token.size() == RoomLimits::kTokenLength);
                FUZZ_CHECK(join->name.empty() || SanitizePlayerName(join->name) == Optional<String>(join->name));
                FUZZ_CHECK(join->ticket.size() <= RoomLimits::kMaxTicketBytes && (join->token.empty() || join->ticket.empty()));
            } else if (const auto* action = std::get_if<ActionMessage>(&*parsed)) {
                FUZZ_CHECK(IsObjectText(action->action));
            } else if (const auto* list = std::get_if<ListRoomsMessage>(&*parsed)) {
                FUZZ_CHECK(!list->game.empty() && list->game.size() <= RoomLimits::kMaxGameNameBytes);
            } else if (const auto* record = std::get_if<GetRecordMessage>(&*parsed)) {
                FUZZ_CHECK(!record->game.empty() && record->game.size() <= RoomLimits::kMaxGameNameBytes);
                FUZZ_CHECK(record->ticket.size() <= RoomLimits::kMaxTicketBytes);
            } else if (const auto* deletion = std::get_if<DeleteAccountMessage>(&*parsed)) {
                FUZZ_CHECK(!deletion->ticket.empty() && deletion->ticket.size() <= RoomLimits::kMaxTicketBytes);
            }
        }

        // ---- Server messages ------------------------------------------------------------------------------------------------------------

        /// The text the server would send for a message it read: the builders are the inverse of the parser. Empty for a type the builders do not know
        String RebuildServerText(const ServerMessage& message) {
            if (const auto* joined = std::get_if<JoinedMessage>(&message)) {
                return Tests::JoinedText(joined->room, joined->player, joined->token, joined->seat, joined->host, joined->account);
            }
            if (const auto* lobby = std::get_if<LobbyMessage>(&message)) {
                return Tests::LobbyText(*lobby);
            }
            if (const auto* view = std::get_if<ViewMessage>(&message)) {
                return Tests::ViewText(view->room, view->seat, view->version, view->finished, view->view, view->actions, view->timeLeft);
            }
            if (const auto* error = std::get_if<ErrorMessage>(&message)) {
                return Tests::ErrorText(error->code, error->message, error->ref);
            }
            if (const auto* left = std::get_if<LeftMessage>(&message)) {
                return Tests::LeftText(left->reason);
            }
            if (std::holds_alternative<PongMessage>(message)) {
                return Tests::PongText();
            }
            if (const auto* rooms = std::get_if<RoomListMessage>(&message)) {
                return Tests::RoomListText(*rooms);
            }
            if (const auto* record = std::get_if<RecordMessage>(&message)) {
                return Tests::RecordText(record->game, record->record);
            }
            if (std::holds_alternative<AccountDeletedMessage>(message)) {
                return Tests::AccountDeletedText();
            }
            return {};
        }

        /// The `account` flags and the numbers of two reads of one lobby
        bool SameAccounts(const LobbyMessage& a, const LobbyMessage& b) {
            return std::equal(a.seats.begin(), a.seats.end(), b.seats.begin(), b.seats.end(),
                              [](const LobbySeat& left, const LobbySeat& right) { return left.account == right.account && left.number == right.number; });
        }

        /// What a client that read a `rooms` message may rely on: the cap, a code that is a code, counts that fit, options that are plain numbers and flags
        void CheckRoomList(const RoomListMessage& list) {
            FUZZ_CHECK(list.rooms.size() <= RoomLimits::kMaxListedRooms);
            for (const RoomListing& listing : list.rooms) {
                FUZZ_CHECK(NormalizeRoomCode(listing.room) == Optional<String>(listing.room));
                FUZZ_CHECK(listing.seats >= 1 && static_cast<size_t>(listing.seats) <= RoomLimits::kMaxLobbySeats);
                FUZZ_CHECK(listing.taken >= 0 && listing.taken <= listing.seats);
                FUZZ_CHECK(IsTurnLimit(listing.turnLimit));
                if (listing.options.empty()) {
                    continue;
                }
                JsonTape tape;
                FUZZ_CHECK(tape.Parse(listing.options).has_value());
                const JsonView options(tape, 0);
                FUZZ_CHECK(options.IsObject() && options.Size() <= RoomLimits::kMaxLobbyOptions);
                for (const JsonMember member : options.Members()) {
                    FUZZ_CHECK(IsPublicOptionValue(member.value));
                }
            }
        }

        void CheckServerMessage(StringView text, size_t maxBytes) {
            const auto parsed = ParseServerMessage(text, maxBytes);
            const auto shared = ParseServerMessage(SharedTape(), text, maxBytes);
            FUZZ_CHECK(shared.has_value() == parsed.has_value());
            if (!parsed.has_value()) {
                FUZZ_CHECK(SameRefusal(shared.error(), parsed.error()));
            } else {
                FUZZ_CHECK(shared->index() == parsed->index() && RebuildServerText(*shared) == RebuildServerText(*parsed));
            }
            if (!parsed.has_value()) {
                FUZZ_CHECK(IsTidyRefusal(parsed.error(), &IsServerRefusalCode));
                FUZZ_CHECK((text.size() > maxBytes) == (parsed.error().code == RoomErrors::kMessageTooLarge));
                return;
            }
            FUZZ_CHECK(text.size() <= maxBytes);
            FUZZ_CHECK(std::holds_alternative<UnknownServerMessage>(*parsed) || !Tests::ServerTypeOf(*parsed).empty());  // an unknown type may be any string, an empty one too

            if (const auto* joined = std::get_if<JoinedMessage>(&*parsed)) {
                FUZZ_CHECK(joined->token.size() == RoomLimits::kTokenLength);
            } else if (const auto* lobby = std::get_if<LobbyMessage>(&*parsed)) {
                FUZZ_CHECK(lobby->seats.size() <= RoomLimits::kMaxLobbySeats);
                FUZZ_CHECK(IsTurnLimit(lobby->turnLimit));
                FUZZ_CHECK(std::all_of(lobby->seats.begin(), lobby->seats.end(), [](const LobbySeat& seat) { return (!seat.account && !seat.number) || seat.kind == SeatKind::Human; }));
            } else if (const auto* rooms = std::get_if<RoomListMessage>(&*parsed)) {
                CheckRoomList(*rooms);
            } else if (const auto* view = std::get_if<ViewMessage>(&*parsed)) {
                FUZZ_CHECK(!view->timeLeft || IsTurnLimit(*view->timeLeft));
            } else if (const auto* record = std::get_if<RecordMessage>(&*parsed)) {
                FUZZ_CHECK(record->record.data.empty() || IsObjectText(record->record.data));
            }

            // What the builders make of a message that was read reads back, and builds the same text again
            const String rebuilt = RebuildServerText(*parsed);
            if (rebuilt.empty()) {
                FUZZ_CHECK(std::holds_alternative<UnknownServerMessage>(*parsed));
                return;
            }
            const auto again = ParseServerMessage(rebuilt, std::max(maxBytes, rebuilt.size()));
            FUZZ_CHECK(again.has_value());
            FUZZ_CHECK(again->index() == parsed->index());
            if (const auto* view = std::get_if<ViewMessage>(&*parsed)) {
                FUZZ_CHECK(std::get<ViewMessage>(*again).timeLeft == view->timeLeft);
            } else if (const auto* joined = std::get_if<JoinedMessage>(&*parsed)) {
                FUZZ_CHECK(std::get<JoinedMessage>(*again).account == joined->account);
            } else if (const auto* lobby = std::get_if<LobbyMessage>(&*parsed)) {
                FUZZ_CHECK(std::get<LobbyMessage>(*again).turnLimit == lobby->turnLimit);
                FUZZ_CHECK(SameAccounts(std::get<LobbyMessage>(*again), *lobby));
            } else if (const auto* record = std::get_if<RecordMessage>(&*parsed)) {
                const SeatedRecord& read = std::get<RecordMessage>(*again).record;
                FUZZ_CHECK(read.number == record->record.number && read.data == record->record.data);
            } else if (const auto* rooms = std::get_if<RoomListMessage>(&*parsed)) {
                const Vector<RoomListing>& listed = std::get<RoomListMessage>(*again).rooms;
                FUZZ_CHECK(std::equal(rooms->rooms.begin(), rooms->rooms.end(), listed.begin(), listed.end(), [](const RoomListing& a, const RoomListing& b) { return a.turnLimit == b.turnLimit; }));
            }
            FUZZ_CHECK(RebuildServerText(*again) == rebuilt);
        }

        void CheckPlayerName(StringView text) {
            const auto name = SanitizePlayerName(text);
            if (!name.has_value()) {
                return;
            }
            FUZZ_CHECK(name->size() >= RoomLimits::kMinNameBytes && name->size() <= RoomLimits::kMaxNameBytes);
            FUZZ_CHECK(IsValidUtf8WithoutControls(*name));
            FUZZ_CHECK((*name)[0] != ' ' && (*name)[name->size() - 1] != ' ');
            FUZZ_CHECK(text.find(name->c_str()) != StringView::npos);  // the name is a piece of the input: nothing is added
            FUZZ_CHECK(SanitizePlayerName(*name) == name);             // idempotent
        }

    }  // namespace

    void FuzzRoomProtocol(const uint8_t* data, size_t size) {
        if (size == 0) {
            return;
        }
        const bool server = (data[0] & kServerBit) != 0;
        const size_t limitIndex = (data[0] >> RoomProtocolInput::kLimitShift) % std::size(kMessageLimits);
        const StringView text(reinterpret_cast<const char*>(data + 1), size - 1);

        const size_t maxBytes = kMessageLimits[limitIndex] != 0 ? kMessageLimits[limitIndex] : (server ? RoomLimits::kMaxServerMessageBytes : RoomLimits::kMaxMessageBytes);
        if (server) {
            CheckServerMessage(text, maxBytes);
        } else {
            CheckClientMessage(text, maxBytes);
        }
        CheckPlayerName(text);
    }

}  // namespace BECore::Fuzz
