#include "ScenariosPanelModel.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scenario/ScenarioControl.h>
#include <EASTL/algorithm.h>
#include <Generated/ScenariosPanelModel.gen.hpp>
#include <Widgets/EditorLayout/EditorCommands.h>

namespace BECore {

    namespace {

        void AppendFailure(String& out, const ScenarioResult& result) {
            const ScenarioLineReport& failure = *result.failure;
            if (!out.empty()) {
                out += '\n';
            }
            AppendFormat(out, "{}: failed", result.name);
            if (failure.line > 0) {
                AppendFormat(out, " at line {}, {}", failure.line, failure.method);
            }
            AppendFormat(out, "\n  {}\n  expected: {}\n  actual: {}", failure.expectation, failure.expected, failure.actual);
            if (!failure.error.empty()) {
                AppendFormat(out, "\n  error: {}", failure.error);
            }
            for (const String& line : result.logErrors) {
                AppendFormat(out, "\n  log: {}", line);
            }
        }

    }  // namespace

    TypedRef ScenariosPanelModel::GetObject() {
        return TypedRef::Of(_view);
    }

    void ScenariosPanelModel::SetScenarios(ScenarioControl& scenarios) {
        _scenarios = &scenarios;
        _built = false;
    }

    ScenarioControl& ScenariosPanelModel::Scenarios() const {
        return _scenarios != nullptr ? *_scenarios : CoreManager::GetScenarios();
    }

    ScenariosPanelModel::State ScenariosPanelModel::ReadState() const {
        const ScenarioControl& scenarios = Scenarios();
        const ScenarioProgress progress = scenarios.GetProgress();
        return {scenarios.GetRunSerial(), scenarios.GetWriteSerial(), scenarios.GetRecordingOutcome().serial, progress.scenario, progress.step, scenarios.CountEnded(),
                scenarios.IsRunning(),    scenarios.IsRecording()};
    }

    void ScenariosPanelModel::Update() {
        const State state = ReadState();
        if (!_built || state != _shown) {
            Rebuild(state);
        }
        // The field writes the view itself, so this follows it in every frame
        _view.canRecord = !state.running && !state.recording && !_view.recordName.empty();
    }

    void ScenariosPanelModel::OnOpenChanged(bool open) {
        if (open) {
            _built = false;
        }
    }

    void ScenariosPanelModel::OnFocusGained() {
        _built = false;
    }

    bool ScenariosPanelModel::RunCommand(StringView id, StringView argument) {
        const bool one = id == EditorCommandIds::kScenarioRun.View();
        if (id == EditorCommandIds::kScenarioStop.View()) {
            Scenarios().Cancel();
        } else if (one || id == EditorCommandIds::kScenarioRunAll.View()) {
            Optional<StringView> name;
            if (one) {
                name = argument;
            }
            ShowError(Scenarios().Run(name));
        } else if (id == EditorCommandIds::kScenarioRecord.View()) {
            const StringView name = argument.empty() ? StringView(_view.recordName) : argument;
            _recorded.clear();
            ShowError(Scenarios().StartRecording(name));
        } else if (id == EditorCommandIds::kScenarioStopRecording.View()) {
            ShowError(Scenarios().StopRecording());
        } else {
            return false;
        }
        Update();
        return true;
    }

    void ScenariosPanelModel::ShowError(const std::expected<void, ControlError>& result) {
        _view.error.clear();
        if (!result) {
            _view.error = result.error().message;
        }
    }

    void ScenariosPanelModel::Rebuild(const State& state) {
        if (!_built || state.runSerial != _shown.runSerial || state.writeSerial != _shown.writeSerial) {
            ReadList();
        }
        // An error of a button is stale once a run started after it
        if (state.runSerial != _shown.runSerial) {
            _view.error.clear();
            _recorded.clear();
        }
        // After the run's clearing: an outcome a later run made stale is already forgotten
        if (state.recordingSerial != _shown.recordingSerial) {
            const ScenarioRecordingOutcome& outcome = Scenarios().GetRecordingOutcome();
            _view.error = outcome.error;
            _recorded.clear();
            if (outcome.error.empty()) {
                _recorded = outcome.name;
            }
        }
        _built = true;
        _shown = state;
        NoteResults(state.ended);
        _view.running = state.running;
        _view.recording = state.recording;
        _view.showEmpty = _view.rows.empty();
        _view.canRunAll = !state.running && !state.recording && !_view.rows.empty();
        MakeRows(state);
        MakeStatus(state);
        MakeReport(state.ended);
    }

    void ScenariosPanelModel::ReadList() {
        _view.rows.clear();
        for (ScenarioListing& listing : Scenarios().List()) {
            ScenarioPanelRow& row = _view.rows.emplace_back();
            row.name = std::move(listing.name);
            if (listing.error) {
                row.note = std::move(*listing.error);
            } else if (listing.title) {
                row.note = std::move(*listing.title);
            }
        }
    }

    void ScenariosPanelModel::NoteResults(size_t ended) {
        const Vector<ScenarioResult>& results = Scenarios().GetReport().scenarios;
        for (size_t i = 0; i < ended; ++i) {
            const auto found = eastl::find_if(_results.begin(), _results.end(), [&](const Result& result) { return result.name == results[i].name; });
            Result& result = found != _results.end() ? *found : _results.emplace_back();
            result.name = results[i].name;
            result.passed = results[i].passed;
        }
    }

    void ScenariosPanelModel::MakeRows(const State& state) {
        const Vector<ScenarioResult>& results = Scenarios().GetReport().scenarios;
        const String* const underWay = state.running && state.scenario < results.size() ? &results[state.scenario].name : nullptr;
        for (ScenarioPanelRow& row : _view.rows) {
            row.canRun = !state.running && !state.recording;
            row.result.clear();
            row.style = PanelTextStyle::Normal;
            if (underWay != nullptr && row.name == *underWay) {
                row.result = "running";
                continue;
            }
            const auto found = eastl::find_if(_results.begin(), _results.end(), [&row](const Result& result) { return result.name == row.name; });
            if (found != _results.end()) {
                row.result = found->passed ? "passed" : "failed";
                row.style = found->passed ? PanelTextStyle::Success : PanelTextStyle::Error;
            }
        }
    }

    void ScenariosPanelModel::MakeStatus(const State& state) {
        const ScenarioControl& scenarios = Scenarios();
        const ScenarioReport& report = scenarios.GetReport();
        _view.status.clear();
        if (state.recording) {
            AppendFormat(_view.status, "Recording {}: play in the Viewport, then press Stop recording", scenarios.GetRecordingName());
        } else if (!_recorded.empty()) {
            AppendFormat(_view.status, "Recorded {}", _recorded);
        } else if (state.running) {
            const ScenarioProgress progress = scenarios.GetProgress();
            AppendFormat(_view.status, "Running {} of {}: {} of {} call(s) passed", std::min(progress.scenario + 1, progress.scenarioCount), progress.scenarioCount, progress.step, progress.stepCount);
        } else if (state.runSerial > 0) {
            const size_t passed = eastl::count_if(report.scenarios.begin(), report.scenarios.end(), [](const ScenarioResult& result) { return result.passed; });
            AppendFormat(_view.status, "{}{} passed, {} failed", report.cancelled ? "Stopped: " : "", passed, report.scenarios.size() - passed);
        }
    }

    void ScenariosPanelModel::MakeReport(size_t ended) {
        const Vector<ScenarioResult>& results = Scenarios().GetReport().scenarios;
        _view.report.clear();
        for (size_t i = 0; i < ended; ++i) {
            if (results[i].failure) {
                AppendFailure(_view.report, results[i]);
            }
        }
    }

}  // namespace BECore
