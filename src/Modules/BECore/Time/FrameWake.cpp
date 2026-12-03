#include "FrameWake.h"

namespace BECore {

    namespace {

        std::atomic<bool> g_requested{false};
        std::atomic<bool> g_waiting{false};
        // Held while another thread is inside Interrupt(), so a waiter that was taken away is safe to destroy
        Mutex g_waiterMutex{BE_LOCK_SITE("Frame waiter pointer")};
        IFrameWaiter* g_waiter = nullptr;  // written by the main thread under the lock, so that thread reads it without

    }  // namespace

    bool ConditionFrameWaiter::Wait(std::chrono::steady_clock::duration timeout) {
        UniqueLock lock(_mutex);
        _interruption.wait_for(lock, timeout, [this] { return _interrupted; });
        _interrupted = false;
        return false;
    }

    void ConditionFrameWaiter::Interrupt() noexcept {
        {
            LockGuard lock(_mutex);
            _interrupted = true;
        }
        _interruption.notify_one();
    }

    // The order of the two accesses here and the two in FrameWake::Wait is what loses no wake: with sequential consistency either
    // this thread sees the loop waiting, or the loop sees the request before it blocks
    void WakeMainLoop() noexcept {
        g_requested.store(true, std::memory_order_seq_cst);
        if (!g_waiting.load(std::memory_order_seq_cst)) {
            return;
        }
        LockGuard lock(g_waiterMutex);
        if (g_waiter != nullptr) {
            g_waiter->Interrupt();
        }
    }

    namespace FrameWake {

        void SetWaiter(IFrameWaiter* waiter) {
            LockGuard lock(g_waiterMutex);
            g_waiter = waiter;
        }

        IFrameWaiter* GetWaiter() {
            return g_waiter;
        }

        bool IsRequested() noexcept {
            return g_requested.load(std::memory_order_seq_cst);
        }

        void Consume() noexcept {
            g_requested.exchange(false, std::memory_order_seq_cst);
        }

        bool Wait(std::chrono::steady_clock::duration timeout) {
            if (g_waiter == nullptr) {
                return false;
            }
            g_waiting.store(true, std::memory_order_seq_cst);
            const bool pending = IsRequested() ? g_waiter->HasPending() : g_waiter->Wait(timeout);
            g_waiting.store(false, std::memory_order_seq_cst);
            return pending;
        }

    }  // namespace FrameWake

}  // namespace BECore
