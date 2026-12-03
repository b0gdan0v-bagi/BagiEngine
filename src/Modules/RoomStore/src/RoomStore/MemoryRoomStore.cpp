#include "MemoryRoomStore.h"

#include <RoomStore/RoomRecordStep.h>

namespace BECore {

    std::expected<void, ControlError> MemoryRoomStore::Open() {
        return {};
    }

    std::expected<Vector<RoomAccountRecord>, ControlError> MemoryRoomStore::ApplyMatch(StringView game, const SeatedMatch& match, const SeatedRecordRule& rule) {
        Accounts& accounts = _games[String(game)];
        Vector<SeatedRecord> records(match.seats.size());
        for (size_t seat = 0; seat < match.seats.size(); ++seat) {
            if (const auto it = accounts.find(match.seats[seat].account); it != accounts.end()) {
                records[seat] = it->second;
            }
        }
        if (_appliedMatches.find(match.id) == _appliedMatches.end()) {
            if (const auto ran = RunRecordRule(match, rule, records); !ran) {
                return std::unexpected(ran.error());
            }
            for (size_t seat = 0; seat < match.seats.size(); ++seat) {
                const String& account = match.seats[seat].account;
                if (account.empty()) {
                    continue;
                }
                if (IsEmptyRecord(records[seat])) {
                    accounts.erase(account);
                } else {
                    accounts[account] = records[seat];
                }
            }
            _appliedMatches.insert(match.id);
        }
        return TakeAccountRecords(match, records);
    }

    std::expected<SeatedRecord, ControlError> MemoryRoomStore::ReadRecord(StringView game, StringView account) {
        const auto accounts = _games.find(String(game));
        if (accounts == _games.end()) {
            return SeatedRecord{};
        }
        const auto it = accounts->second.find(String(account));
        return it == accounts->second.end() ? SeatedRecord{} : it->second;
    }

    std::expected<void, ControlError> MemoryRoomStore::DeleteAccount(StringView account) {
        const String key(account);
        for (auto& game : _games) {
            game.second.erase(key);
        }
        return {};
    }

}  // namespace BECore
