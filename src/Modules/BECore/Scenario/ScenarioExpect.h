#pragma once

#include <BECore/Control/ControlTypes.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Types/Types.h>
#include <expected>

namespace BECore {

    /// A value or a log line in a failure is cut to this many bytes
    inline constexpr size_t kScenarioTextLimit = 300;

    /// Lines of the log a `logClean` or `logNoErrors` failure shows
    inline constexpr size_t kScenarioLogLinesShown = 5;

    /// How long an `event` expectation without a `timeout` waits
    inline constexpr double kDefaultScenarioEventSeconds = 5.0;

    /// @p text cut to kScenarioTextLimit between two characters, with `...` when something was cut
    [[nodiscard]] String CutScenarioText(StringView text);

    /// What a comparison of the line's picture with its `reference` came to; `expected` and `actual` are the texts of a failure
    struct ScenarioReferenceCheck {
        bool ok = true;
        String expected;
        String actual;
    };

    /// What one call came to and what the player knows around it. Views and spans are borrowed for the judgement only
    struct ScenarioOutcome {
        JsonView result;                                    // not valid when the call failed
        const ControlError* error = nullptr;                // null when it succeeded
        Optional<int64_t> versionStep;                      // ScenarioVersionTracker
        Span<const String> events;                          // the pushes taken for the line, `{"data": .., "event": ..}`
        Span<const String> logProblems;                     // Warning, Error and Fatal lines
        Span<const String> logErrors;                       // Error and Fatal lines
        const ScenarioReferenceCheck* reference = nullptr;  // null: none was made
    };

    /// The first expectation of a line that did not hold; `expectation` is the member of `expect` (`error`, `equal`, ...)
    struct ScenarioFailure {
        StringView expectation;
        String expected;
        String actual;
    };

    /// The `version` of an answer: an object with an integer `version` (a bool is not one)
    [[nodiscard]] Optional<int64_t> ScenarioVersionOf(JsonView result);

    /// The version step of an answer: its `version` minus the last one seen in an answer of this run
    class ScenarioVersionTracker {
    public:
        /// Nothing for an answer with no version and for the first one that has it
        [[nodiscard]] Optional<int64_t> StepOf(JsonView result);

    private:
        Optional<int64_t> _last;
    };

    /// Whether @p push (`{"event": name, "data": {..}}`) is the one the `event` expectation @p expectEvent names: the name, and `equal` on `data`
    [[nodiscard]] bool MatchScenarioEvent(JsonView expectEvent, JsonView push);

    /// Refuses a member of @p object that is not in @p known, naming it and @p where
    [[nodiscard]] std::expected<void, String> CheckScenarioMembers(JsonView object, Span<const StringView> known, StringView where);

    /// The shape of an `expect` object: an unknown member or a member of a wrong type is refused with the reason
    [[nodiscard]] std::expected<void, String> CheckScenarioExpect(JsonView expect);

    /**
     * @brief The first expectation of @p expect that @p outcome breaks, or nothing.
     *
     * @p expect has passed CheckScenarioExpect; a view that is not valid asks only for a call without an error.
     */
    [[nodiscard]] Optional<ScenarioFailure> JudgeScenarioExpect(JsonView expect, const ScenarioOutcome& outcome);

}  // namespace BECore
