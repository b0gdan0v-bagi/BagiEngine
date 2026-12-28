#pragma once

// The messages of the room protocol as returned Strings, and their type names, for tests, benches and the fuzz targets (no gtest here)

#include <BECore/Memory/ScratchArena.h>
#include <BECore/Utils/Overload.h>
#include <Common/JsonDoc.h>
#include <Rooms/RoomProtocol.h>
#include <Rooms/RoomWire.h>

namespace BECore::Tests {

    /// What @p append writes into an empty String
    [[nodiscard]] inline String TextOf(FunctionRef<void(String&)> append) {
        String out;
        append(out);
        return out;
    }

    /// Appends a `view` from documents held as text, each written as it is: a fixture has no SeatedView to give the writer
    inline void AppendViewText(String& out, StringView room, int seat, uint64_t version, bool finished, StringView viewJson, StringView actionsJson,
                               Optional<std::chrono::milliseconds> timeLeft = std::nullopt) {
        ScratchScope scratch;
        RoomWireView wire;
        wire.actions = JsonPayload::Text(actionsJson);
        wire.finished = finished;
        wire.room = TextView(room);
        wire.seat = seat;
        if (timeLeft) {
            wire.timeLeftMs = static_cast<uint64_t>(timeLeft->count());
        }
        wire.version = version;
        wire.view = JsonPayload::Text(viewJson);
        JsonWriter writer(out);
        wire.WriteJson(writer);
        EXPECT(writer.IsComplete());
    }

    [[nodiscard]] inline String JoinedText(StringView room, PlayerId player, StringView token, int seat, bool host, bool account = false) {
        return TextOf([&](String& out) { AppendJoinedMessage(out, room, player, token, seat, host, account); });
    }

    [[nodiscard]] inline String LobbyText(const LobbySnapshot& lobby) {
        return TextOf([&](String& out) { AppendLobbyMessage(out, lobby); });
    }

    [[nodiscard]] inline String ViewText(StringView room, int seat, uint64_t version, bool finished, StringView viewJson, StringView actionsJson,
                                         Optional<std::chrono::milliseconds> timeLeft = std::nullopt) {
        return TextOf([&](String& out) { AppendViewText(out, room, seat, version, finished, viewJson, actionsJson, timeLeft); });
    }

    [[nodiscard]] inline String ViewText(StringView room, int seat, uint64_t version, bool finished, const SeatedView& view, const SeatedActions& actions,
                                         Optional<std::chrono::milliseconds> timeLeft = std::nullopt) {
        return TextOf([&](String& out) { AppendViewMessage(out, room, seat, version, finished, view, actions, timeLeft); });
    }

    [[nodiscard]] inline String RoomListText(const RoomListMessage& list) {
        return TextOf([&](String& out) { AppendRoomListMessage(out, list); });
    }

    [[nodiscard]] inline String ErrorText(StringView code, StringView message, StringView ref = {}) {
        return TextOf([&](String& out) { AppendErrorMessage(out, code, message, ref); });
    }

    [[nodiscard]] inline String LeftText(StringView reason) {
        return TextOf([&](String& out) { AppendLeftMessage(out, reason); });
    }

    [[nodiscard]] inline String PongText() {
        return TextOf([](String& out) { AppendPongMessage(out); });
    }

    [[nodiscard]] inline String RecordText(StringView game, const SeatedRecord& record) {
        return TextOf([&](String& out) { AppendRecordMessage(out, game, record); });
    }

    [[nodiscard]] inline String AccountDeletedText() {
        return TextOf([](String& out) { AppendAccountDeletedMessage(out); });
    }

    /// The `type` the client's writer puts on the wire for @p message
    [[nodiscard]] inline String ClientTypeOf(const ClientMessage& message) {
        const JsonDoc written(SerializeClientMessage(message));
        return String(written.Root().Find("type").value_or(JsonView()).Text().value_or(StringView()));
    }

    /// The `type` that @p message was read from
    [[nodiscard]] inline StringView ServerTypeOf(const ServerMessage& message) {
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

}  // namespace BECore::Tests
