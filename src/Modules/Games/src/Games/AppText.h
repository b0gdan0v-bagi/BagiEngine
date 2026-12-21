#pragma once

#include <BECore/Control/ControlTypes.h>
#include <BECore/Types/Types.h>
#include <expected>

namespace BECore {

    class IControllableApp;

    /**
     * @brief The interface of an app as JSON text, for code that has no `JsonWriter` or `JsonView` at hand: the App panel, tests, the tests of an app.
     *
     * Each function calls the interface directly and never records (a recording is made by `ControlledX`, AppControl.h). A text that is not
     * JSON is `invalid_params` with the tape's message; a writer that returns success with an incomplete value is `internal_error`; an error of the app
     * is returned as it is.
     */

    /// WriteState() as compact text
    [[nodiscard]] std::expected<String, ControlError> StateText(const IControllableApp& app);

    /// WriteActions() as compact text, a JSON array
    [[nodiscard]] std::expected<String, ControlError> ActionsText(const IControllableApp& app);

    /// WriteReplayStart() as compact text, a JSON object
    [[nodiscard]] std::expected<String, ControlError> ReplayStartText(const IControllableApp& app);

    /// PerformAction() with @p actionJson (one JSON value); the text the app wrote as its outcome
    [[nodiscard]] std::expected<String, ControlError> PerformActionText(IControllableApp& app, StringView actionJson);

    /// Reset() with @p optionsJson, an object
    std::expected<void, ControlError> ResetText(IControllableApp& app, StringView optionsJson = "{}");

    /// SetState() with @p stateJson
    std::expected<void, ControlError> SetStateText(IControllableApp& app, StringView stateJson);

}  // namespace BECore
