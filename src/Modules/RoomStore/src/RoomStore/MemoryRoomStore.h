#pragma once

#include <RoomStore/IRoomStore.h>

namespace BECore {

    /// The store that lives and dies with its object, for tests: nothing of it survives the process
    class MemoryRoomStore : public IRoomStore {
    public:
        std::expected<void, ControlError> Open() override;
        std::expected<Vector<RoomAccountRecord>, ControlError> ApplyMatch(StringView game, const SeatedMatch& match, const SeatedRecordRule& rule) override;
        std::expected<SeatedRecord, ControlError> ReadRecord(StringView game, StringView account) override;
        std::expected<void, ControlError> DeleteAccount(StringView account) override;

    private:
        using Accounts = HashMap<String, SeatedRecord>;

        HashMap<String, Accounts> _games;
        HashSet<String> _appliedMatches;
    };

}  // namespace BECore
