#pragma once

#include <BECore/Control/ControlTypes.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <Games/SeatedRecords.h>
#include <Rooms/RoomRecords.h>
#include <expected>

// What every backend of IRoomStore does between reading the old records of a match and writing the new ones: here, so that no backend stores what
// another would refuse. In each of these `records` holds one entry per seat of `match`, in seat order

namespace BECore {

    /// True for a record that holds nothing: a store keeps none for it
    [[nodiscard]] bool IsEmptyRecord(const SeatedRecord& record);

    /**
     * @brief Runs @p rule over @p records and checks what it left for the accounts of the match: `data` is empty or the text of one JSON object within
     * RoomLimits::kMaxRecordDataBytes and RoomLimits::kMaxRecordJsonDepth. The entries without an account are not looked at: they are not stored.
     *
     * @return record_rule_failed when there is no rule, it said false or a record of an account fails the check.
     */
    [[nodiscard]] std::expected<void, ControlError> RunRecordRule(const SeatedMatch& match, const SeatedRecordRule& rule, Span<SeatedRecord> records);

    /// One entry per seat of @p match: what @p read answers for a seat with an account, an empty record for the others. The first error of @p read ends it
    [[nodiscard]] std::expected<Vector<SeatedRecord>, ControlError> ReadSeatRecords(const SeatedMatch& match, FunctionRef<std::expected<SeatedRecord, ControlError>(const String& account)> read);

    /// Hands @p write the entry of each seat of @p match that has an account. The first error of @p write ends it
    [[nodiscard]] std::expected<void, ControlError> WriteSeatRecords(const SeatedMatch& match, Span<const SeatedRecord> records,
                                                                     FunctionRef<std::expected<void, ControlError>(const String& account, const SeatedRecord& record)> write);

    /// The accounts of @p match, each with its entry of @p records, which are moved out
    [[nodiscard]] Vector<RoomAccountRecord> TakeAccountRecords(const SeatedMatch& match, Span<SeatedRecord> records);

}  // namespace BECore
