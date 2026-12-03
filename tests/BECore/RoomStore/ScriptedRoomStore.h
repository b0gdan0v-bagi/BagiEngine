#pragma once

#include <BECore/Format/Format.h>
#include <BECore/Threading/ConditionVariable.h>
#include <BECore/Threading/LockGuards.h>
#include <BECore/Threading/Mutex.h>
#include <BECore/Types/Types.h>
#include <Common/Wait.h>
#include <RoomStore/IRoomStore.h>
#include <RoomStore/MemoryRoomStore.h>
#include <algorithm>
#include <gtest/gtest.h>

namespace BECore::Tests {

    /**
     * @brief A MemoryRoomStore that a test makes fail or stall while a worker's thread calls it, and that remembers the calls.
     *
     * A call is written down as `open`, `apply <match id>`, `read <account>` or `delete <account>` when it starts.
     */
    class ScriptedRoomStore : public IRoomStore {
    public:
        /// Every call fails as one to a database that cannot be reached
        void SetDown(bool down) {
            LockGuard lock(_mutex);
            _down = down;
        }

        /// The next @p count calls of ApplyMatch fail like that
        void FailApplies(int count) {
            LockGuard lock(_mutex);
            _applyFailures = count;
        }

        /// A call of ApplyMatch does not return until Release()
        void HoldApplies() {
            LockGuard lock(_mutex);
            _held = true;
        }

        void Release() {
            {
                LockGuard lock(_mutex);
                _held = false;
            }
            _released.notify_all();
        }

        [[nodiscard]] Vector<String> Calls() {
            LockGuard lock(_mutex);
            return _calls;
        }

        /// How many calls begin with @p stem
        [[nodiscard]] size_t Count(StringView stem) {
            LockGuard lock(_mutex);
            return static_cast<size_t>(std::count_if(_calls.begin(), _calls.end(), [stem](const String& call) { return StringView(call).starts_with(stem); }));
        }

        std::expected<void, ControlError> Open() override {
            LockGuard lock(_mutex);
            _calls.push_back(String("open"));
            if (_down) {
                return Unreachable();
            }
            return _memory.Open();
        }

        std::expected<Vector<RoomAccountRecord>, ControlError> ApplyMatch(StringView game, const SeatedMatch& match, const SeatedRecordRule& rule) override {
            UniqueLock lock(_mutex);
            _calls.push_back(Format("apply {}", match.id));
            // With a limit, so that a test that fails before its Release() does not hang the run
            EXPECT_TRUE(_released.wait_for(lock, kWaitLimit, [this] { return !_held; })) << "an apply was never released";
            if (_down || _applyFailures > 0) {
                _applyFailures = std::max(_applyFailures - 1, 0);
                return Unreachable();
            }
            return _memory.ApplyMatch(game, match, rule);
        }

        std::expected<SeatedRecord, ControlError> ReadRecord(StringView game, StringView account) override {
            LockGuard lock(_mutex);
            _calls.push_back(Format("read {}", account));
            if (_down) {
                return Unreachable();
            }
            return _memory.ReadRecord(game, account);
        }

        std::expected<void, ControlError> DeleteAccount(StringView account) override {
            LockGuard lock(_mutex);
            _calls.push_back(Format("delete {}", account));
            if (_down) {
                return Unreachable();
            }
            return _memory.DeleteAccount(account);
        }

    private:
        [[nodiscard]] static std::unexpected<ControlError> Unreachable() {
            return std::unexpected(MakeControlError(RoomStoreErrors::kStorageUnavailable, "the scripted store is down"));
        }

        Mutex _mutex{BE_LOCK_SITE("Scripted room store")};
        ConditionVariable _released;
        MemoryRoomStore _memory;
        Vector<String> _calls;
        int _applyFailures = 0;
        bool _down = false;
        bool _held = false;
    };

}  // namespace BECore::Tests
