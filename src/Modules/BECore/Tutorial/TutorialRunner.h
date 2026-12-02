#pragma once

#include <BECore/Tutorial/TutorialData.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstddef>
#include <cstdint>
#include <expected>

namespace BECore {

    class Context;
    class ITutorialHost;

    /// Where a runner is: no tutorial, a step that waits to start, a step that waits to be done
    CORE_ENUM(TutorialPhase, uint8_t, Idle, Waiting, Active)

    /// Why a tutorial did not start
    CORE_ENUM(TutorialStatus, uint8_t, unknown_tutorial, busy)

    struct TutorialError {
        TutorialStatus status = TutorialStatus::unknown_tutorial;
        String message;
    };

    /**
     * @brief Runs one tutorial of a library at a time over the objects of a game (`Tutorial/CLAUDE.md`)
     *
     * The library and the host are borrowed and outlive the runner. The library is one the loader accepted, and it is not moved while a `Context` of the host points at its declaration.
     */
    class TutorialRunner {
    public:
        TutorialRunner(const TutorialLibrary& library, ITutorialHost& host);
        ~TutorialRunner() = default;

        TutorialRunner(const TutorialRunner&) = delete;
        TutorialRunner& operator=(const TutorialRunner&) = delete;
        TutorialRunner(TutorialRunner&&) = delete;
        TutorialRunner& operator=(TutorialRunner&&) = delete;

        /// The first step of the tutorial begins to wait. Refused for an id the library has not and while a tutorial runs. The id is compared as text, never interned
        [[nodiscard]] std::expected<void, TutorialError> Start(StringView tutorialId);

        /// Looks at the conditions of the current step and makes at most one change of phase, so every phase is seen for a frame. Allocates nothing
        void Update();

        /// The player confirms: ends an active step that has `confirm`; false otherwise
        bool Confirm();

        /// For tools and QA: ends the current step at once, waiting or active, as if it were done; false when idle
        bool Advance();

        /// The player leaves the tutorial, which ends as skipped; false when idle
        bool Skip();

        /// The game leaves the tutorial unfinished (a scene change); nothing when idle
        void Stop();

        [[nodiscard]] TutorialPhase GetPhase() const {
            return _phase;
        }

        /// The tutorial that runs, null when idle
        [[nodiscard]] const TutorialDefinition* GetTutorial() const {
            return _tutorial;
        }

        /// The step that waits or is active, null when idle
        [[nodiscard]] const TutorialStep* GetStep() const {
            return _tutorial != nullptr ? &_tutorial->steps[_step] : nullptr;
        }

        /// Grows with every change of the phase, the step or the tutorial: what a screen over the tutorial rebuilds on
        [[nodiscard]] uint64_t GetVersion() const {
            return _version;
        }

    private:
        /// Where the current step leads: a position in the tutorial, or its number of steps for the end
        [[nodiscard]] size_t FindNextStep(const Context* context) const;

        void EndStep(const Context* context);
        /// The step at @p index begins to wait; past the last one the tutorial is over
        void EnterStep(size_t index);
        void EndRun();
        void SetPhase(TutorialPhase phase);

        const TutorialLibrary& _library;
        ITutorialHost& _host;
        const TutorialDefinition* _tutorial = nullptr;
        size_t _step = 0;
        uint64_t _version = 0;
        TutorialPhase _phase = TutorialPhase::Idle;
    };

}  // namespace BECore
