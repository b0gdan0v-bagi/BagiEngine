#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Scenario/ScenarioReport.h>
#include <BECore/Types/Types.h>

namespace BECore {

    // The answers of `scenario_list`, `scenario_write` and `scenario_run` (`ScenarioControl.cpp`) and the `result` of the job `scenario`
    // (`.claude/rules/control-scenario-api.md`)

    /// One scenario of `scenario_list`; `error` is why it cannot be run
    struct ScenarioListItemAnswer {
        BE_CLASS(ScenarioListItemAnswer)

        BE_REFLECT_FIELD Optional<String> error;
        BE_REFLECT_FIELD String name;
        BE_REFLECT_FIELD Optional<String> title;
    };

    /// `scenario_list`
    struct ScenarioListAnswer {
        BE_CLASS(ScenarioListAnswer)

        BE_REFLECT_FIELD Vector<ScenarioListItemAnswer> scenarios;
    };

    /// `scenario_list {name}`
    struct ScenarioTextAnswer {
        BE_CLASS(ScenarioTextAnswer)

        BE_REFLECT_FIELD Optional<String> error;
        BE_REFLECT_FIELD String name;
        BE_REFLECT_FIELD String text;
        BE_REFLECT_FIELD Optional<String> title;
    };

    /// `scenario_write`
    struct ScenarioWriteAnswer {
        BE_CLASS(ScenarioWriteAnswer)

        BE_REFLECT_FIELD String name;
        BE_REFLECT_FIELD String path;
        BE_REFLECT_FIELD uint64_t steps = 0;
    };

    /// `scenario_run`
    struct ScenarioRunAnswer {
        BE_CLASS(ScenarioRunAnswer)

        BE_REFLECT_FIELD Optional<String> job;
        BE_REFLECT_FIELD uint64_t scenarios = 0;
    };

    /// One scenario of a report; the members from `actual` to `params` are those of a failed one
    struct ScenarioResultAnswer {
        BE_CLASS(ScenarioResultAnswer)

        BE_REFLECT_FIELD Optional<String> actual;
        BE_REFLECT_FIELD Optional<String> error;
        BE_REFLECT_FIELD Optional<String> expectation;
        BE_REFLECT_FIELD Optional<String> expected;
        BE_REFLECT_FIELD uint64_t frames = 0;
        BE_REFLECT_FIELD Optional<uint32_t> line;
        BE_REFLECT_FIELD Optional<Vector<String>> log;
        BE_REFLECT_FIELD Optional<String> method;
        BE_REFLECT_FIELD String name;
        BE_REFLECT_FIELD Optional<String> params;
        BE_REFLECT_FIELD bool passed = false;
        BE_REFLECT_FIELD Optional<Vector<String>> pictures;
        BE_REFLECT_FIELD double seconds = 0.0;
        BE_REFLECT_FIELD Optional<Vector<String>> updated;
        BE_REFLECT_FIELD double worstFrameMs = 0.0;
    };

    /// The `result` of an ended job
    struct ScenarioReportAnswer {
        BE_CLASS(ScenarioReportAnswer)

        BE_REFLECT_FIELD bool cancelled = false;
        BE_REFLECT_FIELD uint64_t failed = 0;
        BE_REFLECT_FIELD uint64_t passed = 0;
        BE_REFLECT_FIELD Vector<ScenarioResultAnswer> scenarios;
    };

    /// The first @p finished scenarios of @p report, those that have ended
    [[nodiscard]] ScenarioReportAnswer MakeScenarioReportAnswer(const ScenarioReport& report, size_t finished);

}  // namespace BECore
