#pragma once

#include <BECore/Tutorial/TutorialData.h>
#include <BECore/Tutorial/TutorialDeliveries.h>
#include <BECore/Tutorial/TutorialProgress.h>
#include <BECore/Tutorial/TutorialText.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/PassKey.h>
#include <cstddef>
#include <cstdint>
#include <expected>

namespace BECore {

    class Context;
    class ITutorialHost;
    class TutorialHub;
    class UIStrings;

    /// Where a runner is: no tutorial, a step that waits to start, a step that waits to be done
    CORE_ENUM(TutorialPhase, uint8_t, Idle, Waiting, Active)

    /// Why a tutorial did not start
    CORE_ENUM(TutorialStatus, uint8_t, unknown_tutorial, busy, finished, missing_situation, situation_failed)

    struct TutorialError {
        TutorialStatus status = TutorialStatus::unknown_tutorial;
        String message;
    };

    /**
     * @brief Runs one tutorial of a library at a time over the objects of a game (`Tutorial/CLAUDE.md`)
     *
     * The library, the host, the progress and the string table are borrowed and outlive the runner. The library is one the loader accepted, and it is not moved while a `Context` of the host points at
     * its declaration.
     */
    class TutorialRunner {
    public:
        TutorialRunner(const TutorialLibrary& library, ITutorialHost& host, TutorialProgress& progress, UIStrings& strings);
        ~TutorialRunner();

        TutorialRunner(const TutorialRunner&) = delete;
        TutorialRunner& operator=(const TutorialRunner&) = delete;
        TutorialRunner(TutorialRunner&&) = delete;
        TutorialRunner& operator=(TutorialRunner&&) = delete;

        /**
         * @brief The tutorial runs: from its first step, or on from the step its progress stopped at
         *
         * Refused for an id the library has not, while a tutorial runs, for a tutorial that was completed or skipped and for one that names a situation the host has not. `situation_failed` is a
         * run that began and ended at once, unfinished, because the host could not prepare its first step. A run that has only steps to pass over is completed within the call. The id is
         * compared as text, never interned.
         */
        [[nodiscard]] std::expected<void, TutorialError> Start(StringView tutorialId);

        /// What is known of the tutorial is forgotten and it starts as new. It answers as `Start` does, save `finished`; a refusal that begins no run forgets nothing
        [[nodiscard]] std::expected<void, TutorialError> Replay(StringView tutorialId);

        /// Looks at the conditions and the delivered events of the current step and makes at most one change of phase, so every phase is seen for a frame. A steady one allocates nothing
        void Update();

        /// The player confirms: ends an active step that has `confirm`; false otherwise
        bool Confirm();

        /// For tools and QA: ends the current step at once, waiting or active, as if it were done; false when idle
        bool Advance();

        /// The player leaves the tutorial, which ends as skipped; false when idle
        bool Skip();

        /// The game leaves the tutorial unfinished (a scene change); nothing when idle
        void Stop();

        /// Offers this runner to the tools that reach @p hub, in the place of any other, until `Detach` or the end of either of the two
        void AttachTo(TutorialHub& hub);

        /// The tools no longer reach this runner; nothing when it is attached nowhere
        void Detach();

        /// The hub holds this runner no more
        void LoseHub(PassKey<TutorialHub>) {
            _hub = nullptr;
        }

        /// The game the runner was made over: what shows a step asks it where a rect of the game is
        [[nodiscard]] ITutorialHost& GetHost() const {
            return _host;
        }

        [[nodiscard]] const TutorialLibrary& GetLibrary() const {
            return _library;
        }

        [[nodiscard]] const TutorialProgress& GetProgress() const {
            return _progress;
        }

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

        /// The position of the current step in its tutorial, 0 when idle
        [[nodiscard]] size_t GetStepIndex() const {
            return _step;
        }

        /// The text of the active step in the current language with its values, as the last change of phase or `Update` read them; empty when no step is active or it has none
        [[nodiscard]] StringView GetText() const {
            return _text.Get();
        }

        /// The events the run listens to; none when idle
        [[nodiscard]] size_t GetListenedEventCount() const {
            return _deliveries.GetEventCount();
        }

        /// Grows with every change of the phase, the step, the tutorial or the text: what a screen over the tutorial rebuilds on
        [[nodiscard]] uint64_t GetVersion() const {
            return _version;
        }

    private:
        /// The tutorial of the id when a run of it could begin now
        [[nodiscard]] std::expected<const TutorialDefinition*, TutorialError> FindStartable(StringView tutorialId) const;

        [[nodiscard]] std::expected<void, TutorialError> Run(const TutorialDefinition& tutorial);
        /// Where the step at @p index leads: a position in the tutorial, or its number of steps for the end
        [[nodiscard]] size_t FindNextStep(size_t index, const Context* context) const;

        void LookForStart(const Context* context);
        void LookForEnd(const Context* context);
        /// The current step is done; the deliveries held are those the next wait may hear
        void EndStep(const Context* context);
        /**
         * @brief The run moves to the step at @p index, passes over what it has to and waits at the first step it does not; past the last one the tutorial is completed
         *
         * The host prepares the situation of the step last, and may leave or move the run from there: the caller touches nothing of the run afterwards. An error is the host's refusal.
         */
        std::expected<void, TutorialError> EnterStep(size_t index, const Context* context);
        std::expected<void, TutorialError> PrepareSituation();
        void Activate(const Context* context);
        void Finish(TutorialRecordState state);
        void EndRun();
        void SetPhase(TutorialPhase phase);

        const TutorialLibrary& _library;
        ITutorialHost& _host;
        TutorialProgress& _progress;
        /// A flag per step of the running tutorial: an earlier run showed it, and this one has not come to it yet
        Vector<bool> _passOver;
        TutorialDeliveries _deliveries;
        TutorialText _text;
        TutorialHub* _hub = nullptr;
        const TutorialDefinition* _tutorial = nullptr;
        size_t _step = 0;
        uint64_t _version = 0;
        TutorialPhase _phase = TutorialPhase::Idle;
    };

}  // namespace BECore
