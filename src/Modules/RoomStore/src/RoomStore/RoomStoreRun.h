#pragma once

#include <BECore/Control/ControlTypes.h>
#include <Games/SeatedGameRegistry.h>
#include <RoomStore/IRoomStore.h>
#include <Rooms/RoomRecords.h>

namespace BECore {

    /// A request of a hub run against a store
    struct RoomStoreRun {
        /// What goes back to the hub
        RoomRecordResult result;
        /// The store's error (RoomStoreErrors) while `result.ok` is false: it says whether another try is worth anything
        ControlError error;
    };

    /// Runs @p request against @p store, an Apply with the record rule that @p registry has for its game (none is record_rule_failed). Blocks as
    /// the store does, and reads @p registry only
    [[nodiscard]] RoomStoreRun RunRoomRecordRequest(IRoomStore& store, const SeatedGameRegistry& registry, const RoomRecordRequest& request);

}  // namespace BECore
