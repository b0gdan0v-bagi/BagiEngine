#pragma once

#include <BECore/Control/ControlTypes.h>
#include <BECore/Types/Types.h>
#include <Games/SeatedRecords.h>
#include <Rooms/RoomErrors.h>
#include <Rooms/RoomRecords.h>
#include <expected>

namespace BECore {

    /// Error codes of a store
    namespace RoomStoreErrors {
        /// The database cannot be reached or refused the operation: worth a retry
        inline constexpr StringView kStorageUnavailable = RoomErrors::kStorageUnavailable;
        /// The record rule said false or left a record that may not be stored (RoomRecordStep.h): nothing is stored, the match is not marked as
        /// applied, and a retry is pointless
        inline constexpr StringView kRecordRuleFailed = "record_rule_failed";
    }  // namespace RoomStoreErrors

    /**
     * @brief Where the records of the players are kept: one record per game and account, and the ids of the matches already applied.
     *
     * Every call blocks, and one thread at a time calls. A call connects first when it has to, so a store outlives a database that was down. A call
     * that fails leaves nothing half done, and since a match is applied once by its id it may always be repeated (also when the failure came too late
     * to tell whether the write happened). No error message holds an account id, a record or the address of the database.
     */
    class IRoomStore {
    public:
        virtual ~IRoomStore() = default;

        /// Connects and makes the schema; does nothing when that is done
        [[nodiscard]] virtual std::expected<void, ControlError> Open() = 0;

        /**
         * @brief Applies @p match of @p game once, in one transaction: reads the records of its accounts, runs @p rule over them (RunRecordRule),
         * stores what it left (an empty record is no record) and remembers `match.id`. A match whose id the store knows changes nothing.
         *
         * @return The record of every account of the match as it is after the call, in seat order.
         */
        [[nodiscard]] virtual std::expected<Vector<RoomAccountRecord>, ControlError> ApplyMatch(StringView game, const SeatedMatch& match, const SeatedRecordRule& rule) = 0;

        /// The record of @p account in @p game; an empty record when there is none
        [[nodiscard]] virtual std::expected<SeatedRecord, ControlError> ReadRecord(StringView game, StringView account) = 0;

        /// Removes the records of @p account in every game; an account with none is no error. The ids of applied matches stay: they name no account
        [[nodiscard]] virtual std::expected<void, ControlError> DeleteAccount(StringView account) = 0;
    };

}  // namespace BECore
