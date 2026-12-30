#pragma once

#include <BECore/Format/Format.h>
#include <BECore/Types/Types.h>
#include <Rooms/RoomProtocol.h>

namespace BECore::Tests {

    inline constexpr int kListedRooms = 20;
    inline constexpr int kLobbySeats = 4;

    /// The lobby and the room list that the read and the write benchmarks measure, so their figures are of the same messages
    inline LobbySnapshot MakeBenchLobby() {
        LobbySnapshot lobby;
        lobby.room = "ABCDE";
        lobby.game = "cards";
        lobby.phase = RoomPhase::Lobby;
        lobby.hostSeat = 0;
        lobby.seats = {{0, SeatKind::Human, "Ann", true}, {1, SeatKind::Human, "Bob", false}, {2, SeatKind::Computer, {}, false}, {3, SeatKind::Empty, {}, false}};
        lobby.options = R"({"fast":true,"rounds":3})";
        return lobby;
    }

    inline RoomListMessage MakeBenchRoomList() {
        RoomListMessage list;
        list.game = "cards";
        for (int i = 0; i < kListedRooms; ++i) {
            RoomListing listing;
            listing.room = Format("ROOM{}", i % 10);
            listing.host = "Host name";
            listing.taken = i % kLobbySeats;
            listing.seats = kLobbySeats;
            listing.started = i % 2 == 0;
            listing.options = R"({"fast":true,"rounds":3})";
            list.rooms.push_back(listing);
        }
        return list;
    }

}  // namespace BECore::Tests
