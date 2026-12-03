#include "SDLFrameWaiter.h"

#include <Events/ApplicationEvents.h>
#include <SDL3/SDL.h>

namespace BECore {

    SDLFrameWaiter::~SDLFrameWaiter() {
        Detach();
    }

    void SDLFrameWaiter::Attach() {
        // Asked at each Attach: SDL_Quit forgets the registrations
        _wakeEvent = SDL_RegisterEvents(1);
        if (_wakeEvent == 0) {
            LOG_WARNING("SDL events: no user event for the main loop ({}), another thread cannot end its wait early", SDL_GetError());
        }
        FrameWake::SetWaiter(this);
        Subscribe<ApplicationEvents::ApplicationCleanUpEvent, &SDLFrameWaiter::LeaveFrameWake>(this);
    }

    void SDLFrameWaiter::Detach() {
        LeaveFrameWake();
        UnsubscribeAll();
    }

    void SDLFrameWaiter::LeaveFrameWake() {
        if (FrameWake::GetWaiter() == this) {
            FrameWake::SetWaiter(nullptr);
        }
    }

    bool SDLFrameWaiter::Wait(std::chrono::steady_clock::duration timeout) {
        // Up: a wait cut short of a deadline would be followed by another of less than a millisecond, which SDL would not block for
        const auto milliseconds = std::chrono::ceil<std::chrono::milliseconds>(timeout).count();
        if (milliseconds > 0) {
            SDL_WaitEventTimeout(nullptr, static_cast<Sint32>(std::min<int64_t>(milliseconds, std::numeric_limits<Sint32>::max())));
        }
        return HasPending();
    }

    bool SDLFrameWaiter::HasPending() {
        SDL_PumpEvents();
        // A wait of SDL leaves its poll sentinel in the queue. It is no event, and an SDL_PollEvent loop would stop at it before the events behind it
        SDL_FlushEvent(SDL_EVENT_POLL_SENTINEL);
        return SDL_HasEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
    }

    void SDLFrameWaiter::Interrupt() noexcept {
        if (_wakeEvent != 0) {
            SDL_Event event{};
            event.type = _wakeEvent;
            SDL_PushEvent(&event);  // any thread; a full queue ends the wait by itself
        }
    }

}  // namespace BECore
