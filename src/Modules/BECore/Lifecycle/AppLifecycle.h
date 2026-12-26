#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <chrono>
#include <cstdint>

namespace BECore {

    /// What a person asks to leave by: the app, or the run mode whose widgets are made anew
    CORE_ENUM(LeaveKind, uint8_t, Quit, ModeSwitch)

    /**
     * @brief The life of the app as a phone gives it: background and foreground, low memory, and the Back button; and a person's request
     * to leave, which an owner of unsaved work may hold back. `CoreManager::GetLifecycle()`.
     *
     * The platform (`SDLEventsProvider`, from SDL's event watch, the only place SDL lets an app act before it blocks in the background) calls
     * EnterBackground(), EnterForeground(), OnLowMemory() and HandleBack(); the rest of the engine and the games read the state and the events
     * of `LifecycleEvents.h`. Not PlayPause: the tools' pause stays as it is across a stay in the background. Main thread only.
     */
    class AppLifecycle {
    public:
        /// A Back handler: true when it took the press (closed a popup, went back a screen), false to pass it to the one below
        using BackHandler = MoveOnlyFunction<bool()>;
        /// Asked before a person leaves: true when it took the request, so that the caller does nothing (the guard acts later, or never).
        /// It must not set or remove a guard from inside the call
        using LeaveGuard = MoveOnlyFunction<bool(LeaveKind)>;

        /// Emits EnterBackgroundEvent, then stops the sound; a second call before EnterForeground() does nothing
        void EnterBackground();

        /// Starts the sound again, moves the clock's mark to @p now (`Time::Rebase`: the time away is no frame), then emits EnterForegroundEvent;
        /// nothing when the app is not in the background
        void EnterForeground(std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now());

        [[nodiscard]] bool IsInBackground() const {
            return _inBackground;
        }

        /// Emits LowMemoryEvent, then drops the engine's caches that load again on use: the cached resources no handle holds, the UI box
        /// textures and the glyph atlases
        void OnLowMemory();

        /// Adds a handler on top: the newest is asked first. @return its id (never 0), for RemoveBackHandler()
        uint32_t AddBackHandler(BackHandler handler);

        /// Adds a handler that is asked only for a press BackEvent left untaken: an answer that must not hide the press from the app, such as a
        /// question before the quit. @return its id, as AddBackHandler() does
        uint32_t AddBackGuard(BackHandler guard);

        /// Removes the handler or the guard of @p id; it may remove itself or another one while Back is handled
        void RemoveBackHandler(uint32_t id);

        /// Takes the press whose InputEvents::BackEvent is being delivered, so that nothing after it answers. @return true for the first call of a delivery;
        /// false for a later one and outside a delivery
        bool TakeBack();

        /// The Back of a phone: OfferBack(), and when nobody takes it QuitEvent is emitted (the system's own answer to Back on a first screen).
        /// @return true when it was taken. A call from inside a handler does nothing and is false
        bool HandleBack();

        /// Back without the quit: a focused text field takes it and loses the focus; else the UI first (`UIInput::DispatchBack`, a window that a canvas shows),
        /// then the handlers, newest first, until one takes it, then InputEvents::BackEvent (TakeBack()), then the guards, newest first.
        /// @return true when it was taken; false also for a call from inside a handler
        bool OfferBack();

        [[nodiscard]] size_t GetBackHandlerCount() const;

        /// The one leave guard, in place of any before it. @return its id (never 0), for RemoveLeaveGuard()
        uint32_t SetLeaveGuard(LeaveGuard guard);

        /// Removes the guard of @p id; nothing when another one has taken its place
        void RemoveLeaveGuard(uint32_t id);

        /// Asks the guard. @return true when it took the request; false with no guard
        bool OfferLeave(LeaveKind kind);

        /// A person's quit (the window's close button, the OS): QuitEvent unless the guard takes it. A program's own quit (the control API,
        /// a replay, the idle exit) emits QuitEvent itself, so that it never waits for a person
        void RequestQuit();

        /// Back to the state of a new app: in the foreground, no handlers and no leave guard (tests)
        void Reset();

    private:
        struct Handler {
            uint32_t id = 0;
            BackHandler call;
            bool guard = false;
        };

        uint32_t AddBack(BackHandler handler, bool guard);
        /// Asks the handlers, or the guards, among the first @p count entries, newest first
        bool AskBack(size_t count, bool guards);
        bool EmitBack();

        Vector<Handler> _backHandlers;  ///< oldest first; an entry removed while OfferBack() runs keeps its place with id 0 until it ends
        uint32_t _nextId = 1;
        LeaveGuard _leaveGuard;
        uint32_t _leaveGuardId = 0;  ///< 0 with no guard
        bool _inBackground = false;
        bool _handlingBack = false;
        bool _deliveringBack = false;  ///< BackEvent is being delivered, so TakeBack() counts
        bool _backTaken = false;
    };

}  // namespace BECore
