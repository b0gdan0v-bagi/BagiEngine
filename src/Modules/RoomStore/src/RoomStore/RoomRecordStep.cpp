#include "RoomRecordStep.h"

#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <RoomStore/IRoomStore.h>
#include <Rooms/RoomLimits.h>

namespace BECore {

    namespace {

        std::unexpected<ControlError> RuleFailed(StringView why) {
            return std::unexpected(MakeControlError(RoomStoreErrors::kRecordRuleFailed, String(why)));
        }

        bool IsStorableData(const String& data, JsonTape& tape) {
            if (data.empty()) {
                return true;
            }
            if (data.size() > RoomLimits::kMaxRecordDataBytes || IsJsonNestedDeeperThan(data, RoomLimits::kMaxRecordJsonDepth)) {
                return false;
            }
            return tape.Parse(data).has_value() && JsonView(tape, 0).IsObject();
        }

    }  // namespace

    bool IsEmptyRecord(const SeatedRecord& record) {
        return record.data.empty() && !record.number.has_value();
    }

    std::expected<void, ControlError> RunRecordRule(const SeatedMatch& match, const SeatedRecordRule& rule, Span<SeatedRecord> records) {
        if (!rule) {
            return RuleFailed("the game has no record rule");
        }
        if (!rule(match, records)) {
            return RuleFailed("the record rule refused the match");
        }
        JsonTape tape;
        for (size_t seat = 0; seat < match.seats.size(); ++seat) {
            if (!match.seats[seat].account.empty() && !IsStorableData(records[seat].data, tape)) {
                return RuleFailed("the record rule left data that is no JSON object within the limits");
            }
        }
        return {};
    }

    Vector<RoomAccountRecord> TakeAccountRecords(const SeatedMatch& match, Span<SeatedRecord> records) {
        Vector<RoomAccountRecord> taken;
        for (size_t seat = 0; seat < match.seats.size(); ++seat) {
            if (!match.seats[seat].account.empty()) {
                taken.push_back(RoomAccountRecord{match.seats[seat].account, std::move(records[seat])});
            }
        }
        return taken;
    }

}  // namespace BECore
