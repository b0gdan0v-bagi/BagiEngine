#pragma once

#include <BECore/Types/Fifo.h>
#include <Fuzz/FuzzRoomInput.h>
#include <Fuzz/FuzzTargets.h>
#include <RoomStore/MemoryRoomStore.h>
#include <RoomStore/RoomStoreRun.h>

namespace BECore::Fuzz {

    /// The records of the hub of FuzzRoomHub: a store in memory and the requests that wait for it. The target and the recorder of the seeds drive
    /// one each in the same way, so a recorded session replays. It outlives the calls of the hub, as the registry outlives it
    class FuzzRoomRecords {
    public:
        explicit FuzzRoomRecords(const SeatedGameRegistry& registry) : _registry(registry) {}

        /// After RoomHub::EnableAccounts
        void Enable(RoomHub& hub) {
            hub.EnableRecords([this](RoomRecordRequest request) { _waiting.push_back(std::move(request)); });
        }

        /// What a Tick asks for, after the hub's own tick
        void OnTick(RoomHubInput::Delivery delivery, RoomHub& hub, RoomTime now) {
            switch (delivery) {
                case RoomHubInput::Delivery::Keep:
                    break;
                case RoomHubInput::Delivery::Hold:
                    _held = true;
                    break;
                case RoomHubInput::Delivery::Release:
                    _held = false;
                    break;
                case RoomHubInput::Delivery::RunOne:
                    AnswerOne(hub, now, true);
                    break;
                case RoomHubInput::Delivery::FailOne:
                    AnswerOne(hub, now, false);
                    break;
            }
        }

        /// After every operation
        void AnswerUnlessHeld(RoomHub& hub, RoomTime now) {
            while (!_held && !_waiting.empty()) {
                AnswerOne(hub, now, true);
            }
        }

    private:
        void AnswerOne(RoomHub& hub, RoomTime now, bool reachable) {
            if (_waiting.empty()) {
                return;
            }
            const RoomRecordRequest request = std::move(_waiting.front());
            _waiting.pop_front();
            RoomRecordResult result = MakeFailedRecordResult(request);
            if (reachable) {
                RoomStoreRun run = RunRoomRecordRequest(_store, _registry, request);
                // Nothing a client sends makes a match or a request that the store or the demo rule refuses
                FUZZ_CHECK(run.result.ok);
                result = std::move(run.result);
            }
            hub.OnRecordResult(result, now);
        }

        const SeatedGameRegistry& _registry;
        MemoryRoomStore _store;
        Fifo<RoomRecordRequest> _waiting;
        bool _held = false;
    };

}  // namespace BECore::Fuzz
