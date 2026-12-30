#pragma once

#include <BECore/Control/ControlJobs.h>
#include <BECore/Scenario/ScenarioJobKind.h>
#include <BECore/Scenario/ScenarioRecorder.h>
#include <BECore/Scenario/ScenarioRunner.h>
#include <BECore/Types/Types.h>
#include <expected>

namespace BECore {

    class ControlCall;
    class ControlService;
    class FileSystem;
    class IScenarioHost;
    struct ScenarioWriteAnswer;

    /// The error codes of the `scenario_*` methods, beside those of ScenarioErrors
    namespace ScenarioControlErrors {
        inline constexpr StringView kUnknownScenario = "unknown_scenario";
        inline constexpr StringView kBadScenario = "bad_scenario";
    }  // namespace ScenarioControlErrors

    /// A scenario of the project as a list shows it
    struct ScenarioListing {
        String name;
        Optional<String> title;
        Optional<String> error;  // why its file cannot be run
    };

    /**
     * @brief The scenarios of the project, their runs and their recording: the folder, the runner, the recorder, the job `scenario` and the methods `scenario_list`,
     * `scenario_write` and `scenario_run` (`.claude/rules/control-scenario-api.md`). Main thread.
     *
     * The folder is `scenarios/` of the top content root, outside `config/` and `assets/`, so no export takes it. With a content overlay, files
     * are written under the overlay and looked for there first.
     */
    class ScenarioControl {
    public:
        /// @p service, @p host and @p files outlive this
        ScenarioControl(ControlService& service, IScenarioHost& host, const FileSystem& files);
        ~ScenarioControl();

        ScenarioControl(const ScenarioControl&) = delete;
        ScenarioControl& operator=(const ScenarioControl&) = delete;

        /// Grows with every run that started, whoever started it
        [[nodiscard]] uint64_t GetRunSerial() const {
            return _job.GetOperation();
        }

        /// Grows with every file `scenario_write` wrote; a file changed by other means does not move it
        [[nodiscard]] uint64_t GetWriteSerial() const {
            return _writeSerial;
        }

        /// Sorted by name
        [[nodiscard]] Vector<ScenarioListing> List() const;

        /// Starts a run of the scenario @p name, of every one when there is none; `unknown_scenario` and what ScenarioRunner::Start refuses
        [[nodiscard]] std::expected<void, ControlError> Run(Optional<StringView> name, bool updateReferences = false, IntrusivePtr<ControlClient> asker = {});

        /// ScenarioRecorder::SetInputDoors()
        void SetInputDoors(UIInput& input, InputMap& keys) {
            _recorder.SetInputDoors(input, keys);
        }

        /// Records a play session into the scenario @p name (ScenarioRecorder::Start), which StopRecording() writes; `invalid_params` for a bad name,
        /// `busy` during a run
        [[nodiscard]] std::expected<void, ControlError> StartRecording(StringView name);

        /// ScenarioRecorder::Stop()
        [[nodiscard]] std::expected<void, ControlError> StopRecording() {
            return _recorder.Stop();
        }

        [[nodiscard]] bool IsRecording() const {
            return _recorder.IsRecording();
        }

        /// The scenario being recorded, empty outside a recording
        [[nodiscard]] const String& GetRecordingName() const {
            return _recorder.GetName();
        }

        /// A run that started afterwards takes the name and the error away
        [[nodiscard]] const ScenarioRecordingOutcome& GetRecordingOutcome() const {
            return _recorder.GetOutcome();
        }

        /// ScenarioRunner::SetPictureCodec()
        void SetPictureCodec(const ScenarioPictureCodec& codec) {
            _runner.SetPictureCodec(codec);
        }

        void Cancel() {
            _runner.Cancel();
        }

        [[nodiscard]] bool IsRunning() const {
            return _runner.IsRunning();
        }

        [[nodiscard]] const ScenarioReport& GetReport() const {
            return _runner.GetReport();
        }

        [[nodiscard]] ScenarioProgress GetProgress() const {
            return _runner.GetProgress();
        }

        [[nodiscard]] size_t CountEnded() const {
            return _runner.CountEnded();
        }

        /// ScenarioRunner::BeforeDrain() and AfterDrain()
        void BeforeDrain() {
            _runner.BeforeDrain();
        }
        void AfterDrain() {
            _runner.AfterDrain();
        }

    private:
        /// Checks and writes a whole scenario file; `bad_scenario` of a text the reader refuses changes nothing
        [[nodiscard]] std::expected<ScenarioWriteAnswer, ControlError> Write(StringView name, StringView text);

        /// Where files are written; a file is looked for here and then in the folder of the content root
        [[nodiscard]] String GetWriteFolder() const;
        [[nodiscard]] Vector<String> GetReadFolders() const;
        /// The path of the file of @p name; empty when there is none
        [[nodiscard]] String FindFile(StringView name) const;
        [[nodiscard]] Vector<String> ListNames() const;
        [[nodiscard]] ScenarioRunEntry Load(StringView name, StringView path) const;

        void HandleList(ControlCall& call) const;
        void HandleWrite(ControlCall& call);
        void HandleRun(ControlCall& call);

        ControlService& _service;
        const FileSystem& _files;
        ScenarioRunner _runner;
        ScenarioRecorder _recorder;
        ScenarioJobKind _job;
        ControlJobKindHandle _jobHandle;
        uint64_t _writeSerial = 0;
    };

}  // namespace BECore
