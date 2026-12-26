#pragma once

#include <BECore/Types/Types.h>
#include <expected>

namespace BECore {

    /// The `scenario` number of a header this engine reads and writes
    inline constexpr int64_t kScenarioFormatVersion = 1;

    /// A scenario comes from a project that may be somebody else's: what a reader and a run take of it is bounded
    namespace ScenarioLimits {
        inline constexpr size_t kMaxFileBytes = 4 * 1024 * 1024;
        /// Below ControlService::kMaxRequestBytes, so a line always fits the request the runner makes of it
        inline constexpr size_t kMaxLineBytes = 512 * 1024;
        inline constexpr size_t kMaxSteps = 10000;
        inline constexpr double kMaxWithinSeconds = 300.0;
    }  // namespace ScenarioLimits

    struct ScenarioHeader {
        String app;
        Vector<String> flags;
        Optional<String> title;
        Optional<String> scene;       // opened before the play
        Optional<String> state;       // a state dump beside the scenario, loaded after the play starts
        Optional<double> maxFrameMs;  // above 0
    };

    struct ScenarioStep {
        String method;
        String params;  // the text of a JSON object as written; empty when the line has none
        String expect;  // the same; it has passed CheckScenarioExpect
        Optional<String> note;
        Optional<double> within;  // seconds of game time the expectation has to come true in
        uint32_t line = 0;        // of the file, from 1; 0 for a step that was not read
    };

    struct Scenario {
        ScenarioHeader header;
        Vector<ScenarioStep> steps;
    };

    struct ScenarioFileError {
        uint32_t line = 0;  // 0: the file as a whole
        String message;
    };

    /// Reads the JSON lines of a scenario; anything the format does not allow is refused with its line
    [[nodiscard]] std::expected<Scenario, ScenarioFileError> ParseScenario(StringView text);

    /// The scenario as lines, one object per line with its members in a fixed order
    [[nodiscard]] String WriteScenario(const Scenario& scenario);

    /// `file:line: message`
    [[nodiscard]] String DescribeScenarioError(StringView file, const ScenarioFileError& error);

}  // namespace BECore
