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

    std::expected<Vector<SeatedRecord>, ControlError> ReadSeatRecords(const SeatedMatch& match, FunctionRef<std::expected<SeatedRecord, ControlError>(const String& account)> read) {
        Vector<SeatedRecord> records(match.seats.size());
        for (size_t seat = 0; seat < match.seats.size(); ++seat) {
            if (match.seats[seat].account.empty()) {
                continue;
            }
            auto record = read(match.seats[seat].account);
            if (!record) {
                return std::unexpected(std::move(record.error()));
            }
            records[seat] = std::move(*record);
        }
        return records;
    }

    std::expected<void, ControlError> WriteSeatRecords(const SeatedMatch& match, Span<const SeatedRecord> records,
                                                       FunctionRef<std::expected<void, ControlError>(const String& account, const SeatedRecord& record)> write) {
        for (size_t seat = 0; seat < match.seats.size(); ++seat) {
            if (match.seats[seat].account.empty()) {
                continue;
            }
            if (auto written = write(match.seats[seat].account, records[seat]); !written) {
                return written;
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
