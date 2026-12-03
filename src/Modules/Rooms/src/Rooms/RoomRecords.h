#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <Games/SeatedRecords.h>
#include <Rooms/RoomTypes.h>
#include <cstdint>

// The port between a RoomHub and whatever keeps the records (.claude/rules/rooms-records.md): the hub says what it wants as plain data and the
// caller brings the answer back, so the hub does no input or output and waits for none

namespace BECore {

    /// The record of one account, as a store gives it back
    struct RoomAccountRecord {
        /// The account id. In no message and no log line
        String account;
        SeatedRecord record;
    };

    /// Apply a settled match to the records of its accounts, read the record of one account, delete everything kept of one account
    CORE_ENUM(RoomRecordOp, uint8_t, Apply, Read, Delete)

    /// What a hub asks of the storage
    struct RoomRecordRequest {
        /// Unique in the hub's life: the result carries it back
        uint64_t id = 0;
        RoomRecordOp op = RoomRecordOp::Read;
        /// The connection that is waiting for the answer; 0 for a request of the hub's own
        ConnectionId connection = 0;
        /// The game of the records; empty for Delete, which is for every game
        String game;
        /// The account of a Read or a Delete
        String account;
        /// The match of an Apply
        SeatedMatch match;
    };

    /// The answer to a RoomRecordRequest, whose members of the same names it repeats
    struct RoomRecordResult {
        uint64_t id = 0;
        RoomRecordOp op = RoomRecordOp::Read;
        ConnectionId connection = 0;
        String game;
        String account;
        /// False when the storage did not do it
        bool ok = false;
        /// As the storage holds them now: of every account of an Apply, of the one account of a Read (an empty record for none), nothing for a Delete
        Vector<RoomAccountRecord> records;
    };

    /// The result that says @p request was not done, which whatever runs it starts from
    [[nodiscard]] inline RoomRecordResult MakeFailedRecordResult(const RoomRecordRequest& request) {
        RoomRecordResult result;
        result.id = request.id;
        result.op = request.op;
        result.connection = request.connection;
        result.game = request.game;
        result.account = request.account;
        return result;
    }

    /// Takes a request away to be run. It must not call back into the hub; the result goes to RoomHub::OnRecordResult later, from the hub's caller.
    /// The results of the requests that succeed have to arrive in the order of the requests
    using RoomRecordSubmit = MoveOnlyFunction<void(RoomRecordRequest)>;

}  // namespace BECore
