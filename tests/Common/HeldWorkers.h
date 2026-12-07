#pragma once

#include <Common/Wait.h>
#include <TaskSystem/ThreadPool.h>
#include <atomic>
#include <thread>

namespace BECore::Tests {

    /// Holds every worker of a pool in a job until Release(). Declared after the pool and stops it at its end: a failed check leaves no worker held and no job on a dead flag
    class HeldWorkers {
    public:
        explicit HeldWorkers(ThreadPool& pool) : _pool(pool) {
            const size_t workers = pool.GetThreadCount();
            for (size_t i = 0; i < workers; ++i) {
                pool.Submit([this] {
                    _holding.fetch_add(1);
                    while (!_release.load(std::memory_order_acquire)) {
                        std::this_thread::yield();
                    }
                });
            }
            _allHeld = WaitUntil([&] { return _holding.load() == workers; });
        }
        ~HeldWorkers() {
            Release();
            _pool.Shutdown();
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
        bool _allHeld = false;
    };

}  // namespace BECore::Tests
