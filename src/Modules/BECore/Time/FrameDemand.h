#pragma once

#include <BECore/Animation/AnimationFrameClass.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <chrono>
#include <cstdint>

namespace BECore {

    class FrameDemand;

    /// Always: every iteration of the main loop runs a frame. OnDemand: a frame runs when something asks for it, else the loop waits
    CORE_ENUM(FramePacingMode, uint8_t, Always, OnDemand)

    /**
     * @brief What a plan tells the loop to do.
     *
     * Frame: run one now. Paced: only a capped decorative loop asks, wait for its next frame; game time goes on and the next frame
     * measures it as usual. Sleep: nothing asks; the wait is skipped in game time (`Time::SkipWait`).
     */
    CORE_ENUM(FramePlanKind, uint8_t, Frame, Paced, Sleep)

    struct FramePacingParams {
        static constexpr double kDefaultDecorativeFps = 30.0;
        static constexpr double kDefaultDecorativeInterval = 1.0 / kDefaultDecorativeFps;
        static constexpr double kDefaultIdleSeconds = 30.0;

        FramePacingMode mode = FramePacingMode::Always;
        double decorativeInterval = kDefaultDecorativeInterval;  ///< seconds from the start of a frame to the next one that only a decorative loop asks for
        double idleSeconds = kDefaultIdleSeconds;                ///< seconds without input after which decorative loops are held; zero or less: never
        bool lowPower = false;                                   ///< decorative loops are held whatever the input does
    };

    /// What the engine's services say at the moment of a plan
    struct FrameSources {
        bool eventsPending = false;                                    ///< platform events wait to be taken
        bool workPending = false;                                      ///< something is queued for the next frame
        bool fullRate = false;                                         ///< a service needs every frame
        bool gamePaused = false;                                       ///< game time stands: a game deadline neither bounds a wait nor passes
        Optional<std::chrono::steady_clock::time_point> wallDeadline;  ///< the nearest one of the services
        Optional<double> gameSecondsLeft;                              ///< game seconds to the nearest game deadline of the services
        double gameTime = 0.0;                                         ///< `Time::GetTotalTime()`, what `WakeAtGameTime` is measured against
        double timeScale = 1.0;                                        ///< game seconds per wall second
    };

    struct FramePlan {
        FramePlanKind kind = FramePlanKind::Frame;
        std::chrono::steady_clock::duration wait{};  ///< Paced, Sleep: the longest wait before the next plan
        double awaitedGameSeconds = 0.0;             ///< Sleep: how far game time may move over this wait (`Time::SkipWait`)
    };

    /**
     * @brief The demand of an activity that lives across frames, held while it does (`FrameDemand::Hold`). Move-only.
     *
     * It must not outlive the FrameDemand it came from. A default-made or moved-from token holds nothing.
     */
    class FrameToken {
    public:
        FrameToken() = default;
        FrameToken(FrameToken&& other) noexcept;
        FrameToken& operator=(FrameToken&& other) noexcept;
        FrameToken(const FrameToken&) = delete;
        FrameToken& operator=(const FrameToken&) = delete;
        ~FrameToken();

        /// Gives the demand back; harmless on a token that holds nothing
        void Release() noexcept;

        [[nodiscard]] bool IsHeld() const {
            return _demand != nullptr;
        }

    private:
        friend class FrameDemand;
        FrameToken(FrameDemand& demand, AnimationFrameClass frameClass) noexcept;

        FrameDemand* _demand = nullptr;
        AnimationFrameClass _frameClass = AnimationFrameClass::FiniteEffect;
    };

    /**
     * @brief Who asks for the next frame of the main loop, and how long the loop may wait when nobody does (`Time/CLAUDE.md`).
     *
     * Main thread only; another thread uses `WakeMainLoop()` (`FrameWake.h`). It reads no clock: every moment is passed in. Nothing
     * here allocates. The loop calls `Plan`, and wraps a frame it runs in `BeginFrame` / `EndFrame`.
     *
     * With `FramePacingMode::Always` every plan is a frame and nothing is held.
     */
    class FrameDemand {
    public:
        using Clock = std::chrono::steady_clock;

        /// Frames that run after the last one something asked for, so that what it changed is drawn and its followers can ask
        static constexpr int kSettleFrames = 2;

        /// Longest wait without a plan: what polls and says no deadline is looked at this often
        static constexpr Clock::duration kMaxSleep = std::chrono::seconds(1);

        /// A game deadline this close is reached: the sum of the skipped waits may end a rounding error short of it
        static constexpr double kGameTimeTolerance = 1e-9;

        FrameDemand() = default;
        FrameDemand(const FrameDemand&) = delete;
        FrameDemand& operator=(const FrameDemand&) = delete;

        /// The settings of the pacing, all of them at once
        void Configure(const FramePacingParams& params) {
            _params = params;
        }

        [[nodiscard]] const FramePacingParams& GetParams() const {
            return _params;
        }

        /// Demands frames of @p frameClass for as long as the token lives
        [[nodiscard]] FrameToken Hold(AnimationFrameClass frameClass);

        /// A demand of one plan: a system that runs in a frame says it there, and says it again in the next one while it lasts
        void Need(AnimationFrameClass frameClass);

        /// One more frame (and the settle frames after it); also from outside a frame
        void Request() {
            _requested = true;
        }

        /**
         * @brief Run a frame when game time reaches @p totalTime (`Time::GetTotalTime()`) at the latest.
         *
         * Like WakeAt(), it is forgotten when the next frame begins: whoever still waits says it again there. Waits between the two
         * keep it.
         */
        void WakeAtGameTime(double totalTime);

        /// Run a frame at the moment @p when at the latest
        void WakeAt(Clock::time_point when);

        /// The person did something at @p now: the idle time of the decorative loops starts again
        void NoteInput(Clock::time_point now);

        /// Changes `FramePacingParams::lowPower`; a change asks for a frame, so that what it holds or lets go can act
        [[deprecated("use Configure, then Request")]] void SetLowPower(bool lowPower);

        /// Whether decorative loops stand still now: they neither ask for frames nor should they advance in one that runs anyway
        [[nodiscard]] bool IsDecorativeHeld() const;

        /// What the loop does at @p now
        [[nodiscard]] FramePlan Plan(Clock::time_point now, const FrameSources& sources);

        /// A frame starts: the wake, the request, the needs and the deadlines said so far are taken, the frame says its own
        void BeginFrame(Clock::time_point now);

        void EndFrame();

        /// Back to a new demand at the default settings, the wake taken. Tokens that are held stay counted
        void Reset();

    private:
        friend class FrameToken;

        static constexpr size_t kFrameClassCount = EnumUtils<AnimationFrameClass>::Count();

        void Observe(Clock::time_point now);
        void Release(AnimationFrameClass frameClass) noexcept;
        [[nodiscard]] bool IsDemanded(AnimationFrameClass frameClass) const;

        FramePacingParams _params;
        Array<uint32_t, kFrameClassCount> _held{};
        Array<bool, kFrameClassCount> _needed{};
        Optional<Clock::time_point> _wallDeadline;
        Optional<double> _gameDeadline;
        Optional<Clock::time_point> _lastInput;  // the first moment seen counts as input
        Optional<Clock::time_point> _frameStart;
        Clock::time_point _now{};
        int _owedFrames = kSettleFrames;  // frames that run without anything asking; a new loop owes its settle frames
        bool _requested = false;
    };

}  // namespace BECore
