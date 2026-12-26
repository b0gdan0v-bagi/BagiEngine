#include "ScenarioJobKind.h"

#include <BECore/Control/JsonWriter.h>
#include <BECore/Scenario/ScenarioAnswers.h>
#include <BECore/Scenario/ScenarioRunner.h>

namespace BECore {

    bool ScenarioJobKind::IsRunning() const {
        return _runner.IsRunning();
    }

    void ScenarioJobKind::Cancel() {
        _runner.Cancel();
    }

    size_t ScenarioJobKind::CountEnded() const {
        // The last one of the report is under way until the runner has moved past it
        return _runner.IsRunning() ? std::min(_runner.GetProgress().scenario, _runner.GetReport().scenarios.size()) : _runner.GetReport().scenarios.size();
    }

    void ScenarioJobKind::Read(ControlJobReading& reading) {
        const ScenarioReport& report = _runner.GetReport();
        const ScenarioProgress progress = _runner.GetProgress();
        if (_runner.IsRunning()) {
            if (progress.scenarioCount > 0) {
                const float lines = progress.stepCount > 0 ? static_cast<float>(progress.step) / static_cast<float>(progress.stepCount) : 0.0f;
                reading.fraction = (static_cast<float>(progress.scenario) + lines) / static_cast<float>(progress.scenarioCount);
            }
            reading.text = "scenario {} of {}, {} of {} line(s) passed"_format(std::min(progress.scenario + 1, progress.scenarioCount), progress.scenarioCount, progress.step, progress.stepCount);
            return;
        }
        const ScenarioReportAnswer answer = MakeScenarioReportAnswer(report, CountEnded());
        reading.text = "{} passed, {} failed"_format(answer.passed, answer.failed);
        if (report.cancelled) {
            reading.state = ControlJobState::Cancelled;
        } else if (answer.failed > 0) {
            reading.state = ControlJobState::Failed;
            reading.error = "{} of {} scenario(s) failed"_format(answer.failed, answer.scenarios.size());
        } else {
            reading.state = ControlJobState::Succeeded;
            reading.fraction = 1.0f;
        }
        JsonWriter writer(reading.result);
        answer.WriteJson(writer);
    }

    ControlJobLineWindow ScenarioJobKind::ReadLines(uint64_t from, size_t max, Vector<ControlJobLine>& out) {
        const size_t ended = CountEnded();
        const Vector<ScenarioResult>& results = _runner.GetReport().scenarios;
        for (size_t i = static_cast<size_t>(std::min<uint64_t>(from, ended)); i < ended && out.size() < max; ++i) {
            const ScenarioResult& result = results[i];
            ControlJobLine& line = out.emplace_back();
            if (result.passed) {
                line.text = "passed {}"_format(result.name);
            } else {
                const ScenarioLineReport& failure = *result.failure;
                line.text = "failed {} at line {}: {}: expected {}, got {}"_format(result.name, failure.line, failure.expectation, failure.expected, failure.actual);
                line.kind = "error";
            }
        }
        return {0, ended};
    }

}  // namespace BECore
