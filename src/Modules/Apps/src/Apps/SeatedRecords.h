#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <cstdint>

// What a game keeps about a player between matches, as plain data. A server that stores it takes the facts of a match (SeatedMatch), hands them with
// the old records to the game's rule and keeps what the rule leaves. The engine reads nothing of a record but its form

namespace BECore {

    /// What is kept for one account of one game
    struct SeatedRecord {
        /// Empty, or the text of a JSON object that only its owner is shown
        String data;
        /// The part of the record that every member of a room may see beside the seat (a rating, say); the game gives it its meaning
        Optional<int64_t> number;
    };

    /// Where the person of a seat was when the match was settled: at the table, with the connection down, or gone for good by leaving
    CORE_ENUM(SeatedSeatEnd, uint8_t, Present, Away, Left)

    /// One seat of a match as it started, and how it ended
    struct SeatedMatchSeat {
        /// False for a seat a computer played from the start
        bool person = false;
        /// The account id of a person who has one; empty for a guest and for a computer. At most one seat of a match holds an account
        String account;
        SeatedSeatEnd end = SeatedSeatEnd::Present;
    };

    /// One match as the record rule gets it
    struct SeatedMatch {
        /// Unique per match: a storage applies a match once by it
        String id;
        /// False for a match broken off before the game was over
        bool finished = false;
        /// The object ISeatedGame::WriteMatchResult wrote, empty when the game wrote none
        String result;
        /// One per seat of the game, in seat order
        Vector<SeatedMatchSeat> seats;
    };

    /**
     * @brief A game's rule of what a match does to the records. `records[i]` comes holding the old record of `seats[i]` (empty for an account with
     * none and for a seat without an account) and is left holding the new one; what is left in an entry without an account is not stored.
     * False: nothing is stored.
     *
     * It must be pure: it runs on the storage's thread, inside the storage's transaction, and may be run again for a match whose transaction
     * failed. It touches no game object and no shared state.
     */
    using SeatedRecordRule = MoveOnlyFunction<bool(const SeatedMatch& match, Span<SeatedRecord> records)>;

}  // namespace BECore
