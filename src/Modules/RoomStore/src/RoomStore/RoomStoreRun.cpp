#include "RoomStoreRun.h"

namespace BECore {

    namespace {

        std::expected<Vector<RoomAccountRecord>, ControlError> Perform(IRoomStore& store, const SeatedGameRegistry& registry, const RoomRecordRequest& request) {
            switch (request.op) {
                case RoomRecordOp::Apply: {
                    const SeatedRecordRule* rule = registry.FindRecordRule(request.game);
                    if (!rule) {
                        return std::unexpected(MakeControlError(RoomStoreErrors::kRecordRuleFailed, "the game has no record rule"));
                    }
                    return store.ApplyMatch(request.game, request.match, *rule);
                }
                case RoomRecordOp::Read: {
                    auto record = store.ReadRecord(request.game, request.account);
                    if (!record) {
                        return std::unexpected(std::move(record.error()));
                    }
                    Vector<RoomAccountRecord> records;
                    records.push_back(RoomAccountRecord{request.account, std::move(*record)});
                    return records;
                }
                case RoomRecordOp::Delete: {
                    if (auto deleted = store.DeleteAccount(request.account); !deleted) {
                        return std::unexpected(std::move(deleted.error()));
                    }
                    return Vector<RoomAccountRecord>();
                }
            }
            return std::unexpected(MakeControlError(RoomStoreErrors::kRecordRuleFailed, "an unknown request"));
        }

    }  // namespace

    RoomStoreRun RunRoomRecordRequest(IRoomStore& store, const SeatedGameRegistry& registry, const RoomRecordRequest& request) {
        RoomStoreRun run;
        run.result.id = request.id;
        run.result.op = request.op;
        run.result.connection = request.connection;
        run.result.game = request.game;
        run.result.account = request.account;
        auto records = Perform(store, registry, request);
        if (!records) {
            run.error = std::move(records.error());
            return run;
        }
        run.result.ok = true;
        run.result.records = std::move(*records);
        return run;
    }

}  // namespace BECore
