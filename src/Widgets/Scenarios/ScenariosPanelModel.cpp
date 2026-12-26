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
        return {scenarios.GetRunSerial(), scenarios.GetWriteSerial(), progress.scenario, progress.step, scenarios.CountEnded(), scenarios.IsRunning()};
    }

    void ScenariosPanelModel::Update() {
        const State state = ReadState();
        if (!_built || state != _shown) {
            Rebuild(state);
        }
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
            const std::expected<void, ControlError> started = Scenarios().Run(name);
            _view.error.clear();
            if (!started) {
                _view.error = started.error().message;
            }
            _view.hasError = !_view.error.empty();
        } else {
            return false;
        }
        Update();
        return true;
    }

    void ScenariosPanelModel::Rebuild(const State& state) {
        if (!_built || state.runSerial != _shown.runSerial || state.writeSerial != _shown.writeSerial) {
            ReadList();
        }
        // An error of a button is stale once a run started after it
        if (state.runSerial != _shown.runSerial) {
            _view.error.clear();
            _view.hasError = false;
        }
        _built = true;
        _shown = state;
        NoteResults(state.ended);
        _view.running = state.running;
        _view.hasRows = !_view.rows.empty();
        _view.showEmpty = _view.rows.empty();
        _view.canRunAll = !state.running && _view.hasRows;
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
            row.canRun = !state.running;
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
        if (state.running) {
            const ScenarioProgress progress = scenarios.GetProgress();
            AppendFormat(_view.status, "Running {} of {}: {} of {} call(s) passed", std::min(progress.scenario + 1, progress.scenarioCount), progress.scenarioCount, progress.step, progress.stepCount);
        } else if (state.runSerial > 0) {
            const size_t passed = eastl::count_if(report.scenarios.begin(), report.scenarios.end(), [](const ScenarioResult& result) { return result.passed; });
            AppendFormat(_view.status, "{}{} passed, {} failed", report.cancelled ? "Stopped: " : "", passed, report.scenarios.size() - passed);
        }
        _view.hasStatus = !_view.status.empty();
    }

    void ScenariosPanelModel::MakeReport(size_t ended) {
        const Vector<ScenarioResult>& results = Scenarios().GetReport().scenarios;
        _view.report.clear();
        for (size_t i = 0; i < ended; ++i) {
            if (results[i].failure) {
                AppendFailure(_view.report, results[i]);
            }
        }
        _view.hasReport = !_view.report.empty();
    }

}  // namespace BECore
