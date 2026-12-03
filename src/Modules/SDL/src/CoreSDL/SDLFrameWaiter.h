#pragma once

#include <BECore/Time/FrameWake.h>
#include <Events/SubscriptionHolder.h>
#include <cstdint>

namespace BECore {

    /**
     * @brief IFrameWaiter over the SDL event queue: a wait ends when any event is there, and Interrupt() pushes a user event of its own.
     *
     * Needs the events of SDL. From Attach() to Detach() it is the waiter of FrameWake; ApplicationCleanUpEvent takes it out of FrameWake too, by a
     * handler subscribed after the window's and so run before it quits SDL. Main thread, Interrupt() any thread.
     */
    class SDLFrameWaiter final : public IFrameWaiter, public SubscriptionHolder {
    public:
        SDLFrameWaiter() = default;
        ~SDLFrameWaiter() override;

        void Attach();
        void Detach();

        bool Wait(std::chrono::steady_clock::duration timeout) override;
        [[nodiscard]] bool HasPending() override;
        void Interrupt() noexcept override;

    private:
        void LeaveFrameWake();

        uint32_t _wakeEvent = 0;  // zero: SDL gave none, and only an event or the timeout ends a wait
    };

}  // namespace BECore
