#include <BECore/Control/JsonViewOps.h>
#include <BECore/Memory/ScratchArena.h>
#include <EASTL/sort.h>
#include <Rooms/RoomProtocol.h>
#include <Rooms/RoomWire.h>

namespace BECore {

    namespace {

        /// The text of a document member of a message: an empty one is the empty object
        [[nodiscard]] StringView DocumentText(const String& text) {
            return text.empty() ? kEmptyRoomDocument : StringView(text.data(), text.size());
        }

        /// `options` of `lobby` and of a `rooms` listing: absent unless there are members
        [[nodiscard]] Optional<JsonPayload> PublicOptions(const String& options) {
            if (!options.empty() && options != kEmptyRoomDocument) {
                return JsonPayload::Text(StringView(options.data(), options.size()));
            }
            return std::nullopt;
        }

        /// `turnLimitMs` of `lobby` and of a `rooms` listing: absent unless the room has a limit
        [[nodiscard]] Optional<uint64_t> RoomTurnLimit(std::chrono::milliseconds limit) {
            if (limit > std::chrono::milliseconds::zero()) {
                return static_cast<uint64_t>(limit.count());
            }
            return std::nullopt;
        }

    }  // namespace

    bool IsPublicOptionValue(JsonView value) {
        return value.IsBool() || value.AsInt64() || value.AsUint64();
    }

    void AppendPublicOptions(String& out, Vector<PublicOptionRef>& options) {
        if (options.empty()) {
            return;
        }
        // Alphabetical, as the DOM kept them (the bytes of the `lobby` message); of two equal keys the first of the document counts
        eastl::sort(options.begin(), options.end(), [](const PublicOptionRef& a, const PublicOptionRef& b) { return a.key != b.key ? a.key < b.key : a.value.Index() < b.value.Index(); });
        JsonWriter writer(out);
        writer.BeginObject();
        for (size_t i = 0; i < options.size(); ++i) {
            if (i == 0 || options[i].key != options[i - 1].key) {
                writer.Key(StringView(options[i].key.data(), options[i].key.size()));
                WriteJson(writer, options[i].value);
            }
        }
        writer.EndObject();
    }

    void AppendClientMessage(String& out, const ClientMessage& message) {
        ScratchScope scratch;  // above the wire structs: they die first, then the scope rewinds
        JsonWriter writer(out);
        std::visit(Overload{
                       [&](const CreateRoomMessage& m) {
                           RoomWireCreateRoom wire;
                           wire.game = TextView(m.game);
                           wire.name = TextView(m.name);
                           wire.options = JsonPayload::Text(DocumentText(m.options));
                           if (m.isPublic) {
                               wire._public = true;
                           }
                           if (m.turnLimit) {
                               wire.turnLimitMs = static_cast<uint64_t>(m.turnLimit->count());
                           }
                           if (!m.ticket.empty()) {
                               wire.ticket = TextView(m.ticket);
                           }
                           wire.WriteJson(writer);
                       },
                       [&](const ActionMessage& m) {
                           RoomWireAction wire;
                           wire.action = JsonPayload::Text(DocumentText(m.action));
                           wire.version = m.version;
                           wire.WriteJson(writer);
                       },
                       [&](const JoinRoomMessage& m) {
                           RoomWireJoinRoom wire;
                           wire.code = TextView(m.code);
                           if (m.IsReconnect()) {
                               wire.token = TextView(m.token);
                           } else {
                               wire.name = TextView(m.name);
                               if (!m.ticket.empty()) {
                                   wire.ticket = TextView(m.ticket);
                               }
                           }
                           wire.WriteJson(writer);
                       },
                       [&](const ChooseSeatMessage& m) {
                           RoomWireChooseSeat wire;
                           wire.seat = m.seat;
                           wire.WriteJson(writer);
                       },
                       [&](const ListRoomsMessage& m) {
                           RoomWireListRooms wire;
                           wire.game = TextView(m.game);
                           wire.WriteJson(writer);
                       },
                       [&](const GetRecordMessage& m) {
                           RoomWireGetRecord wire;
                           wire.game = TextView(m.game);
                           if (!m.ticket.empty()) {
                               wire.ticket = TextView(m.ticket);
                           }
                           wire.WriteJson(writer);
                       },
                       [&](const DeleteAccountMessage& m) {
                           RoomWireDeleteAccount wire;
                           wire.ticket = TextView(m.ticket);
                           wire.WriteJson(writer);
                       },
                       [&](const StartMessage&) { RoomWireStart().WriteJson(writer); },
                       [&](const LeaveMessage&) { RoomWireLeave().WriteJson(writer); },
                       [&](const PingMessage&) { RoomWirePing().WriteJson(writer); },
                   },
                   message);
        EXPECT(writer.IsComplete());
    }

    String SerializeClientMessage(const ClientMessage& message) {
        String out;
        AppendClientMessage(out, message);
        return out;
    }

    void AppendJoinedMessage(String& out, StringView room, PlayerId player, StringView token, int seat, bool host, bool account) {
        ScratchScope scratch;
        RoomWireJoined wire;
        if (account) {
            wire.account = true;
        }
        wire.host = host;
        wire.player = player;
        wire.room = TextView(room);
        wire.seat = seat;
        wire.token = TextView(token);
        JsonWriter writer(out);
        wire.WriteJson(writer);
        EXPECT(writer.IsComplete());
    }

    String MakeJoinedMessage(StringView room, PlayerId player, StringView token, int seat, bool host, bool account) {
        String out;
        AppendJoinedMessage(out, room, player, token, seat, host, account);
        return out;
    }

    void AppendLobbyMessage(String& out, const LobbySnapshot& lobby) {
        ScratchScope scratch;  // the seats are an `ArenaVector`; they go with the message
        RoomWireLobby wire;
        wire.game = TextView(lobby.game);
        wire.host = lobby.hostSeat;
        wire.options = PublicOptions(lobby.options);
        wire.phase = TextView(GetPhaseName(lobby.phase));
        wire.room = TextView(lobby.room);
        wire.turnLimitMs = RoomTurnLimit(lobby.turnLimit);
        wire.seats.reserve(lobby.seats.size());
        for (const LobbySeat& seat : lobby.seats) {
            RoomWireSeat& wireSeat = wire.seats.emplace_back();
            if (seat.kind == SeatKind::Human) {
                if (seat.account) {
                    wireSeat.account = true;
                }
                wireSeat.connected = seat.connected;
                wireSeat.name = TextView(seat.name);
                wireSeat.number = seat.number;
            }
            wireSeat.kind = TextView(GetSeatKindName(seat.kind));
            wireSeat.seat = seat.seat;
        }
        JsonWriter writer(out);
        wire.WriteJson(writer);
        EXPECT(writer.IsComplete());
    }

    String MakeLobbyMessage(const LobbySnapshot& lobby) {
        String out;
        AppendLobbyMessage(out, lobby);
        return out;
    }

    void AppendRoomListMessage(String& out, const RoomListMessage& list) {
        ScratchScope scratch;
        RoomWireRooms wire;
        wire.game = TextView(list.game);
        wire.more = list.more;
        wire.rooms.reserve(list.rooms.size());
        for (const RoomListing& listing : list.rooms) {
            RoomWireListing& wireListing = wire.rooms.emplace_back();
            wireListing.host = TextView(listing.host);
            wireListing.options = PublicOptions(listing.options);
            wireListing.room = TextView(listing.room);
            wireListing.seats = listing.seats;
            wireListing.started = listing.started;
            wireListing.taken = listing.taken;
            wireListing.turnLimitMs = RoomTurnLimit(listing.turnLimit);
        }
        JsonWriter writer(out);
        wire.WriteJson(writer);
        EXPECT(writer.IsComplete());
    }

    String MakeRoomListMessage(const RoomListMessage& list) {
        String out;
        AppendRoomListMessage(out, list);
        return out;
    }

    namespace {

        void SetTimeLeft(RoomWireView& wire, Optional<std::chrono::milliseconds> timeLeft) {
            if (timeLeft) {
                wire.timeLeftMs = static_cast<uint64_t>(timeLeft->count());
            }
        }

    }  // namespace

    void AppendViewMessage(String& out, StringView room, int seat, uint64_t version, bool finished, StringView viewJson, StringView actionsJson, Optional<std::chrono::milliseconds> timeLeft) {
        ScratchScope scratch;
        RoomWireView wire;
        SetTimeLeft(wire, timeLeft);
        wire.actions = JsonPayload::Text(actionsJson);
        wire.finished = finished;
        wire.room = TextView(room);
        wire.seat = seat;
        wire.version = version;
        wire.view = JsonPayload::Text(viewJson);
        JsonWriter writer(out);
        wire.WriteJson(writer);
        EXPECT(writer.IsComplete());
    }

    String MakeViewMessage(StringView room, int seat, uint64_t version, bool finished, StringView viewJson, StringView actionsJson, Optional<std::chrono::milliseconds> timeLeft) {
        String out;
        AppendViewMessage(out, room, seat, version, finished, viewJson, actionsJson, timeLeft);
        return out;
    }

    void AppendViewMessage(String& out, StringView room, int seat, uint64_t version, bool finished, const SeatedView& view, const SeatedActions& actions,
                           Optional<std::chrono::milliseconds> timeLeft) {
        ScratchScope scratch;
        // The payloads are views of these named callables, which outlive the one write below (JsonPayload.h: a temporary lambda does not compile)
        const auto writeView = [&view](JsonWriter& writer) -> std::expected<void, ControlError> {
            view.WriteJson(writer);
            return {};
        };
        const auto writeActions = [&actions](JsonWriter& writer) -> std::expected<void, ControlError> {
            actions.WriteJson(writer);
            return {};
        };
        RoomWireView wire;
        wire.actions = JsonPayload::Streamed(writeActions);
        SetTimeLeft(wire, timeLeft);
        wire.finished = finished;
        wire.room = TextView(room);
        wire.seat = seat;
        wire.version = version;
        wire.view = JsonPayload::Streamed(writeView);
        JsonWriter writer(out);
        wire.WriteJson(writer);
        EXPECT(writer.IsComplete());
    }

    String MakeViewMessage(StringView room, int seat, uint64_t version, bool finished, const SeatedView& view, const SeatedActions& actions, Optional<std::chrono::milliseconds> timeLeft) {
        String out;
        AppendViewMessage(out, room, seat, version, finished, view, actions, timeLeft);
        return out;
    }

    void AppendErrorMessage(String& out, StringView code, StringView message, StringView ref) {
        ScratchScope scratch;
        RoomWireError wire;
        wire.code = TextView(code);
        wire.message = TextView(message);
        if (!ref.empty()) {
            wire.ref = TextView(ref);
        }
        JsonWriter writer(out);
        wire.WriteJson(writer);
        EXPECT(writer.IsComplete());
    }

    String MakeErrorMessage(StringView code, StringView message, StringView ref) {
        String out;
        AppendErrorMessage(out, code, message, ref);
        return out;
    }

    void AppendLeftMessage(String& out, StringView reason) {
        ScratchScope scratch;
        RoomWireLeft wire;
        wire.reason = TextView(reason);
        JsonWriter writer(out);
        wire.WriteJson(writer);
        EXPECT(writer.IsComplete());
    }

    String MakeLeftMessage(StringView reason) {
        String out;
        AppendLeftMessage(out, reason);
        return out;
    }

    void AppendPongMessage(String& out) {
        ScratchScope scratch;
        const RoomWirePong wire;
        JsonWriter writer(out);
        wire.WriteJson(writer);
        EXPECT(writer.IsComplete());
    }

    String MakePongMessage() {
        String out;
        AppendPongMessage(out);
        return out;
    }

    void AppendRecordMessage(String& out, StringView game, const SeatedRecord& record) {
        ScratchScope scratch;
        RoomWireRecord wire;
        if (!record.data.empty()) {
            wire.data = JsonPayload::Text(StringView(record.data.data(), record.data.size()));
        }
        wire.game = TextView(game);
        wire.number = record.number;
        JsonWriter writer(out);
        wire.WriteJson(writer);
        EXPECT(writer.IsComplete());
    }

    String MakeRecordMessage(StringView game, const SeatedRecord& record) {
        String out;
        AppendRecordMessage(out, game, record);
        return out;
    }

    void AppendAccountDeletedMessage(String& out) {
        ScratchScope scratch;
        const RoomWireAccountDeleted wire;
        JsonWriter writer(out);
        wire.WriteJson(writer);
        EXPECT(writer.IsComplete());
    }

    String MakeAccountDeletedMessage() {
        String out;
        AppendAccountDeletedMessage(out);
        return out;
    }

}  // namespace BECore
