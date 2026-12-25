#pragma once

#include <Common/Wait.h>
#include <TaskSystem/ThreadPool.h>
#include <atomic>
#include <thread>

namespace BECore::Tests {

    /// Holds every worker of a pool in a job until Release(). Declared after the pool and stops it at its end: a failed check leaves no worker held and no job on a dead flag.
    /// A pool that others go on using (the task system's) is kept running: the holder waits for its jobs to leave instead
    class HeldWorkers {
    public:
        explicit HeldWorkers(ThreadPool& pool, bool keepsThePool = false) : _pool(pool), _keepsThePool(keepsThePool) {
            const size_t workers = pool.GetThreadCount();
            for (size_t i = 0; i < workers; ++i) {
                pool.Submit([this] {
                    _holding.fetch_add(1);
                    while (!_release.load(std::memory_order_acquire)) {
                        std::this_thread::yield();
                    }
                    _left.fetch_add(1);
                });
            }
            _allHeld = WaitUntil([&] { return _holding.load() == workers; });
        }
        ~HeldWorkers() {
            Release();
            if (!_keepsThePool) {
                _pool.Shutdown();
                return;
            }
            const size_t workers = _pool.GetThreadCount();
            WaitUntil([&] { return _left.load() == workers; });
        }
        HeldWorkers(const HeldWorkers&) = delete;
        HeldWorkers& operator=(const HeldWorkers&) = delete;

        void Release() {
            _release.store(true, std::memory_order_release);
        }

        [[nodiscard]] bool AllHeld() const {
            return _allHeld;
        }

    private:
        ThreadPool& _pool;
        std::atomic<bool> _release{false};
        std::atomic<size_t> _holding{0};
        std::atomic<size_t> _left{0};
        bool _keepsThePool = false;
        bool _allHeld = false;
    };

}  // namespace BECore::Tests
