#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/PassKey.h>
#include <chrono>
#include <cstdint>

namespace BECore {

    class Application;

    /**
     * @brief Frame clock: how long the last frame took, how long the game has run and which fixed steps are due.
     *
     * One instance lives in CoreManager (CoreManager::GetTime()). Application::RunFrame calls Tick() once at the start
     * of every frame, before any event of that frame, so the values do not change while a frame is processed.
     * Scene::Update turns them into SceneFixedUpdateEvent (GetFixedStepCount() times) and SceneUpdateEvent.
     *
     * The clock is separate from the system clock on purpose: Advance() takes the frame time as a number, so a
     * test drives a component with any frame rate without waiting.
     *
     * Frame time is clamped to kMaxFrameTime, so a pause in a debugger or a window drag does not make the game
     * jump ahead and does not queue hundreds of fixed steps.
     *
     * The time scale stretches the measured time of Tick() only: a frame time given as a number (a step, the manual
     * clock, a replay, a test) is what it says.
     *
     * Total time is not only the sum of the frame times: a loop that sleeps (`Time/CLAUDE.md`) moves it, without a
     * frame, over the part of a wait that somebody awaits (SkipWait).
     */
    class Time {
    public:
        using Clock = std::chrono::steady_clock;

        /// Fixed step of logic that must be deterministic, in seconds
        static constexpr double kDefaultFixedDeltaTime = 1.0 / 60.0;

        /// Longest frame the clock reports, in seconds
        static constexpr double kMaxFrameTime = 0.25;

        static constexpr double kNormalTimeScale = 1.0;
        static constexpr double kMinTimeScale = 0.05;
        static constexpr double kMaxTimeScale = 8.0;

        /// What the clock holds of the game's time, for a dump to give back: neither the wall-clock mark nor the frame in progress
        struct State {
            double totalTime = 0.0;
            uint64_t frameCount = 0;
            double accumulator = 0.0;  ///< the fixed-step time no step has taken yet
            double fixedDeltaTime = kDefaultFixedDeltaTime;
            double timeScale = kNormalTimeScale;
        };

        [[nodiscard]] State GetState() const;

        /**
         * @brief Puts the clock at @p state, which holds values the clock itself could have
         *
         * The frame in progress then reads no delta and no fixed step, as a held one, so what is left of it does not move the moment that was set.
         */
        void SetState(const State& state);

        /**
         * @brief Advance by the real time since the previous Tick().
         *
         * The first call only starts the clock and advances by zero, so the time spent loading is not a frame.
         */
        void Tick(PassKey<Application>);

        /// Tick() at the moment @p now; tests pass their own, so the wall clock does not have to pass
        void TickAt(Clock::time_point now);

        /**
         * @brief Advance by @p seconds of frame time (negative values and NaN count as zero, long ones are clamped).
         *
         * Tests call it directly with a fake clock; a stepped frame of a paused game (PlayPause) uses it too. It also
         * moves the wall-clock mark of Tick() to now when the clock has started, so a Tick() after the step measures
         * from the step and not from the last real frame.
         */
        void Advance(double seconds);

        /// Advance() with the wall clock read by the caller
        void AdvanceAt(double seconds, Clock::time_point now);

        /**
         * @brief A frame in which the game does not move (PlayPause, Held): nothing advances.
         *
         * Total time and frame count stand still, the frame time and the fixed steps read zero (the fixed-step
         * remainder is kept), and the wall-clock mark of Tick() moves to now, so the first Tick() after the pause
         * measures one frame and not the time spent paused. @p now is the moment of the frame (tests pass their own).
         */
        void Hold(Clock::time_point now = Clock::now());

        /**
         * @brief A wait of the main loop ended at @p now: the time since the mark of Tick() was slept, not played.
         *
         * Total time grows by the slept seconds (scaled), but by no more than @p awaitedGameSeconds: what somebody was waiting
         * for when the wait began (zero or less: nobody, and game time stands). No frame runs, so there is no frame time, no frame
         * count and no fixed step. The mark moves to @p now and the next Tick() measures at most one nominal frame
         * (kDefaultStepSeconds), however late it comes. Returns the seconds total time grew by; before the first Tick() nothing happens.
         */
        double SkipWait(Clock::time_point now, double awaitedGameSeconds);

        /**
         * @brief Moves the wall-clock mark of Tick() to @p now, so the time since the last frame is no frame (the app came back from the
         * background: `Lifecycle/AppLifecycle.h`). Nothing else changes; before the first Tick() it does nothing
         */
        void Rebase(Clock::time_point now = Clock::now());

        /// Back to the state before the first frame, at the normal time scale; keeps the fixed step
        void Reset();

        /**
         * @brief How many seconds of game time a measured second is, kMinTimeScale to kMaxTimeScale: a value outside is brought to the nearer end, a NaN is
         * ignored. Applied before the clamp to kMaxFrameTime. Takes effect from the next Tick()
         */
        void SetTimeScale(double scale);

        [[nodiscard]] double GetTimeScale() const;

        /// Set the fixed step; a value that is not positive is ignored. Takes effect from the next Advance()
        void SetFixedDeltaTime(double seconds);

        /// Seconds the last frame took (clamped); zero before the first Advance()
        float GetDeltaTime() const;

        /// Seconds of game time since the first frame (the clamped frame times and what SkipWait added)
        double GetTotalTime() const;

        /// Frames advanced so far; the first frame is 1
        uint64_t GetFrameCount() const;

        /// Length of one fixed step, in seconds
        float GetFixedDeltaTime() const;

        /// Fixed steps due in the current frame; the remainder (less than one step) carries over to the next frame
        uint32_t GetFixedStepCount() const;

    private:
        void AdvanceBy(double seconds);

        Optional<Clock::time_point> _lastTick;
        double _fixedDeltaTime = kDefaultFixedDeltaTime;
        double _accumulator = 0.0;
        double _totalTime = 0.0;
        double _timeScale = kNormalTimeScale;
        float _deltaTime = 0.0f;
        uint64_t _frameCount = 0;
        uint32_t _fixedStepCount = 0;
        bool _afterWait = false;  // the next Tick() follows a SkipWait
    };

}  // namespace BECore
