#pragma once

#include <BECore/Types/Types.h>
#include <Games/SeatedRecords.h>

namespace BECore {

    /// The record of one account, as a store gives it back (.claude/rules/rooms-records.md)
    struct RoomAccountRecord {
        /// The account id. In no message and no log line
        String account;
        SeatedRecord record;
    };

}  // namespace BECore
