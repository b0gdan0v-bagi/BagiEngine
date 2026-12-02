#pragma once

#include <BECore/Threading/ConditionVariable.h>
#include <BECore/Threading/Mutex.h>
#include <chrono>

namespace BECore {

    /// The platform half of a wait of the main loop: how it blocks and how another thread ends that (`Time/CLAUDE.md`, "Wakes")
    class IFrameWaiter {
    public:
        virtual ~IFrameWaiter() = default;

        /// Blocks until a platform event arrives, Interrupt() is called or @p timeout passed; returns whether platform events are pending and takes none
        virtual bool Wait(std::chrono::steady_clock::duration timeout) = 0;

        /// Whether platform events are pending; takes none
        [[nodiscard]] virtual bool HasPending() = 0;

        /// Ends the Wait() that is on, or else the next one; any thread
        virtual void Interrupt() noexcept = 0;
    };

    /// The waiter of a program without a platform event queue, and of tests: only Interrupt() and the timeout end its wait
    class ConditionFrameWaiter final : public IFrameWaiter {
    public:
        bool Wait(std::chrono::steady_clock::duration timeout) override;

        [[nodiscard]] bool HasPending() override {
            return false;
        }

        void Interrupt() noexcept override;

    private:
        Mutex _mutex{BE_LOCK_SITE("Frame waiter")};
        ConditionVariable _interruption;
        bool _interrupted = false;
    };

    /**
     * @brief Says that the main loop has something to do: the next plan runs a frame, and a wait that is on ends.
     *
     * Any thread. Whatever hands the main thread a result calls it **after** the result is there. It allocates nothing, and while
     * the loop is not waiting it costs one atomic store and one atomic load.
     */
    void WakeMainLoop() noexcept;

    /// The side of WakeMainLoop() that the main loop uses; main thread only
    namespace FrameWake {

        /// The waiter of the platform, or nullptr. Once this returns, no WakeMainLoop() touches the one set before, so it may be destroyed
        void SetWaiter(IFrameWaiter* waiter);

        [[nodiscard]] IFrameWaiter* GetWaiter();

        /// Whether WakeMainLoop() was called since the last Consume()
        [[nodiscard]] bool IsRequested() noexcept;

        /// Takes the wake: what asked for it is looked at from now on, and a later WakeMainLoop() asks again
        void Consume() noexcept;

        /**
         * @brief Blocks on the waiter for at most @p timeout, not at all when a wake is there already.
         *
         * A wake that arrives while this starts is not lost. Without a waiter it returns at once. Returns whether platform events are
         * pending.
         */
        bool Wait(std::chrono::steady_clock::duration timeout);

    }  // namespace FrameWake

}  // namespace BECore
