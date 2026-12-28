#pragma once

#include <BECore/Control/ControlTypes.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/Types/Types.h>
#include <cstdint>
#include <expected>

namespace BECore {

    /// Error codes of the app methods of the control API (see Apps/CLAUDE.md). An app adds its own where it needs them.
    namespace AppControlErrors {
        inline constexpr StringView kNoActiveApp = ControlErrors::kNoActiveApp;
        inline constexpr StringView kNotControllable = "not_controllable";
        inline constexpr StringView kUnknownApp = "unknown_app";
        [[deprecated("unused by the engine, removed in the next major release")]] inline constexpr StringView kNoActiveModel = "no_active_model";
        inline constexpr StringView kIllegalAction = "illegal_action";
        inline constexpr StringView kUnsupported = "unsupported";
        inline constexpr StringView kReplayNeedsManualClock = "replay_needs_manual_clock";
    }  // namespace AppControlErrors

    /// Events that the app layer pushes to the clients of the control API
    namespace AppControlEvents {
        /// {"app", "version", "state"}: the state version of the active app moved (published at the end of a frame)
        inline constexpr StringView kStateChanged = "state_changed";
    }  // namespace AppControlEvents

    /**
     * @brief What an app offers to an external controller (a program or a model): its state, its legal actions and a way to act.
     *
     * IApp::AsControllable() hands it out. The methods of AppControl (get_state, list_actions, perform_action, ...) call it on
     * the main thread, in frame stage 1b, so a call never races with the app's logic.
     *
     * Everything that comes from the client (the parameters of PerformAction, Reset and SetState) is untrusted: read the `JsonView` with
     * the checked helpers of BECore/Control/ControlParams.h (a wrong type or an integer past 64 bits reads as nothing), and answer a bad value with an error, not an assert. A view is valid for the
     * call only.
     *
     * Every method that writes (WriteState, WriteActions, PerformAction, WriteReplayStart) writes **exactly one value** into the writer it is given
     * (`Null()` for "nothing to say") and returns success, or returns an error, and whatever it wrote is then dropped. A method that returns success
     * and leaves the value incomplete is an `internal_error` of the call, and nothing of it is recorded or sent.
     *
     * Not a BE_CLASS: an app derives from IApp first and owns an adapter that implements this interface.
     */
    class IControllableApp {
    public:
        virtual ~IControllableApp() = default;

        /// Writes the whole state a controller needs to choose an action (the board, the score, whose turn it is, ...): what `get_state`, the `state_changed` push and
        /// replay read
        [[nodiscard]] virtual std::expected<void, ControlError> WriteState(JsonWriter& writer) const = 0;

        /// Writes a JSON array with every action that is legal now; each element is accepted as is by PerformAction()
        [[nodiscard]] virtual std::expected<void, ControlError> WriteActions(JsonWriter& writer) const = 0;

        /**
         * @brief Applies @p action, an object that the app described in WriteActions(), and writes what it did into @p outcome (for example the points it gave).
         *
         * @return an error instead: illegal_action for an action that is not legal now, invalid_params for one that is malformed.
         */
        virtual std::expected<void, ControlError> PerformAction(JsonView action, JsonWriter& outcome) = 0;

        /// Starts the app anew. @p options is an object whose members are the app's (e.g. "seed"); it may be empty
        virtual std::expected<void, ControlError> Reset(JsonView options) = 0;

        /// Loads a state (an app's own form, e.g. {"fen": ".."} for a chess app). The default answers unsupported
        virtual std::expected<void, ControlError> SetState(JsonView state);

        /// Grows with every change a controller has to see (a reset, a committed action); never goes back
        [[nodiscard]] virtual uint64_t GetStateVersion() const = 0;

        /**
         * @brief Whether a recorded session of this app plays back to the same state (Apps/CLAUDE.md, "Record and replay").
         *
         * True only when all randomness comes from the seed of Reset() and delayed tasks follow game time. The default is false.
         */
        [[nodiscard]] virtual bool IsReplayable() const;

        /// Writes the options of Reset() that start this same session again, the seed it drew included, as one object; read right after a Reset(). The default writes `{}`
        [[nodiscard]] virtual std::expected<void, ControlError> WriteReplayStart(JsonWriter& writer) const;
    };

}  // namespace BECore
