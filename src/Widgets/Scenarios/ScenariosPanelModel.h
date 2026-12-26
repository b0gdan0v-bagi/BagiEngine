#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <BECore/Widgets/PanelAssets/PanelElements.h>
#include <Widgets/PanelAssets/IPanelModel.h>
#include <cstdint>

namespace BECore {

    class ScenarioControl;
    struct ControlError;

    /// A scenario of the list
    struct ScenarioPanelRow {
        BE_CLASS(ScenarioPanelRow)

        BE_REFLECT_FIELD String name;
        BE_REFLECT_FIELD String result;  ///< `passed`, `failed`, `running`, or nothing before a run of it
        BE_REFLECT_FIELD PanelTextStyle style = PanelTextStyle::Normal;
        BE_REFLECT_FIELD String note;  ///< the title, or why the file cannot be run
        BE_REFLECT_FIELD bool canRun = false;
    };

    /// What `ScenariosPanel.xml` binds to
    struct ScenariosPanelView {
        BE_CLASS(ScenariosPanelView)

        BE_REFLECT_FIELD bool running = false;
        BE_REFLECT_FIELD bool canRunAll = false;
        BE_REFLECT_FIELD bool recording = false;
        BE_REFLECT_FIELD bool canRecord = false;
        BE_REFLECT_FIELD String recordName;  ///< written by the field
        BE_REFLECT_FIELD bool hasRows = false;
        BE_REFLECT_FIELD bool showEmpty = false;
        BE_REFLECT_FIELD bool hasError = false;
        BE_REFLECT_FIELD bool hasStatus = false;
        BE_REFLECT_FIELD bool hasReport = false;
        BE_REFLECT_FIELD String error;   ///< why the last button started nothing
        BE_REFLECT_FIELD String status;  ///< how far the run is, or how the last one ended
        BE_REFLECT_FIELD String report;  ///< what failed: the line, what was expected and what came
        BE_REFLECT_FIELD Vector<ScenarioPanelRow> rows;
    };

    /**
     * @brief The model of the Scenarios panel asset: a view over the runs of `ScenarioControl`, so a run an agent started shows too
     *
     * Commands: `scenario.run` (the argument is the name), `scenario.runAll`, `scenario.stop`, `scenario.record` (the argument is the name, without one the
     * field `recordName`) and `scenario.stopRecording`. The scenario files are read when the panel opens or takes
     * the focus and when a run starts or `scenario_write` writes one, so a file changed by hand shows after the focus returns. A steady frame reads only
     * counters and allocates nothing.
     */
    class ScenariosPanelModel : public IPanelModel {
        BE_CLASS(ScenariosPanelModel)
    public:
        ScenariosPanelModel() = default;

        [[nodiscard]] TypedRef GetObject() override;
        void Update() override;
        void OnOpenChanged(bool open) override;
        void OnFocusGained() override;
        bool RunCommand(StringView id, StringView argument) override;

        /// The scenarios the panel shows; those of `CoreManager` unless a test sets others. They must outlive the model
        void SetScenarios(ScenarioControl& scenarios);

        [[nodiscard]] const ScenariosPanelView& GetView() const {
            return _view;
        }

    private:
        /// What the view was made from
        struct State {
            uint64_t runSerial = 0;
            uint64_t writeSerial = 0;
            size_t scenario = 0;
            size_t step = 0;
            size_t ended = 0;
            bool running = false;
            bool recording = false;

            bool operator==(const State&) const = default;
        };

        /// The last result of a scenario in a run this model saw
        struct Result {
            String name;
            bool passed = false;
        };

        [[nodiscard]] ScenarioControl& Scenarios() const;
        [[nodiscard]] State ReadState() const;
        /// Reads the files again when @p state says they may differ, then makes the view
        void Rebuild(const State& state);
        void ReadList();
        void NoteResults(size_t ended);
        void MakeRows(const State& state);
        void MakeStatus(const State& state);
        void MakeReport(size_t ended);
        /// Shows why @p result refused, or takes the old reason away
        void ShowError(const std::expected<void, ControlError>& result);

        ScenariosPanelView _view;
        ScenarioControl* _scenarios = nullptr;
        Vector<Result> _results;
        String _recorded;  ///< the scenario the last recording wrote, until a run or another recording
        State _shown;
        bool _built = false;
    };

}  // namespace BECore
