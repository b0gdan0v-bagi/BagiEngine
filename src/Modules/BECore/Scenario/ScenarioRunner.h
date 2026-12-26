#pragma once

#include <BECore/Control/ControlClient.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/RefCounted/RefCounted.h>
#include <BECore/Scenario/ScenarioExpect.h>
#include <BECore/Scenario/ScenarioFile.h>
#include <BECore/Scenario/ScenarioReport.h>
#include <BECore/Utils/EnumUtils.h>
#include <chrono>
#include <expected>

namespace BECore {

    class IScenarioHost;

    /// Why a run is refused, beside `not_editor`
    namespace ScenarioErrors {
        inline constexpr StringView kPlaying = "playing";
        inline constexpr StringView kBusy = "busy";
    }  // namespace ScenarioErrors

    /// One scenario of a run
    struct ScenarioRunEntry {
        String name;
        String folder;  // the real folder of its file: the paths of `state` and `state_load` are relative to it
        Scenario scenario;
        String refusal;  // why the file cannot be played; empty when it can
    };

    CORE_ENUM(ScenarioPhase, uint8_t,
              Idle,        ///< no run
              Begin,       ///< the next scenario starts at the next BeforeDrain()
              Play,        ///< waiting for `play`
              FirstStep,   ///< the frame that starts the app
              LoadState,   ///< the header's `state`
              CheckApp,    ///< `list_apps`, against the header's `app`
              Line,        ///< a line of the file
              EventStep,   ///< a frame while a line's `event` has not arrived
              WithinStep,  ///< a frame before a line with `within` is tried again
              Stop)        ///< waiting for `stop`

    /**
     * @brief Plays scenarios over the control service, one request at a time, as a local client of it.
     *
     * Not one deferred call: that would hold back every other client's requests and outlive the time limit a client waits. The runner moves only in
     * BeforeDrain() and AfterDrain(), which the owner calls around every ControlService::Drain(), in a game frame and in an idle cycle; a reply is
     * only kept when it arrives. Main thread.
     */
    class ScenarioRunner {
    public:
        /// @p service and @p host outlive the runner
        ScenarioRunner(ControlService& service, IScenarioHost& host);
        ~ScenarioRunner();

        ScenarioRunner(const ScenarioRunner&) = delete;
        ScenarioRunner& operator=(const ScenarioRunner&) = delete;

        /// Starts a run over @p entries; `not_editor`, `playing` while a Play runs, `busy` while a run is under way
        [[nodiscard]] std::expected<void, ControlError> Start(Vector<ScenarioRunEntry> entries);

        /// Ends the run after the line under way, which waits no more
        void Cancel();

        [[nodiscard]] bool IsRunning() const {
            return _phase != ScenarioPhase::Idle;
        }

        /// Of the run under way (the scenarios that have started) or of the last one
        [[nodiscard]] const ScenarioReport& GetReport() const {
            return _report;
        }

        [[nodiscard]] ScenarioProgress GetProgress() const;

        /// Right before ControlService::Drain(): a scenario starts here, so its scene switch and its `play` happen in one frame
        void BeforeDrain();

        /// Right after it: the answers that Drain() gave are read, so the person's scene is back in the frame of the `stop`
        void AfterDrain();

    private:
        /// What a reply function, a publish observer and the frame hook hold: all of them may outlive the runner, which then is null
        struct Link : RefCounted {
            ScenarioRunner* runner = nullptr;
            uint64_t frames = 0;
        };

        void Begin();
        void Post(ScenarioPhase phase, StringView method, StringView params = {});
        void OnReply(uint64_t id, const String& text);
        void OnPublish(StringView event, JsonView data);
        void ProcessReply();
        void OnSetupReply(JsonView result, const ControlError* error);
        void StartLine();
        void PostLine();
        void ContinueLine();
        void JudgeLine();
        void PostStop();
        void OnStopReply();
        void JudgeLog();
        void FinishScenario();
        void EndRun();

        /// False after it failed the line: an answer carried errors of the scripts that the line did not ask for
        [[nodiscard]] bool CheckScriptErrors(JsonView result);
        void StopListening();
        void Fail(ScenarioLineReport failure);
        /// A failure of what the runner does around the lines, at the header's line
        void FailRun(StringView method, StringView expectation, StringView expected, StringView actual);
        void FailLine(StringView expectation, StringView expected, StringView actual, uint32_t stepIndex);
        void FailCancelled();

        [[nodiscard]] ScenarioResult& Result() {
            return _report.scenarios.back();
        }
        [[nodiscard]] const ScenarioRunEntry& Entry() const {
            return _entries[_index];
        }

        ControlService& _service;
        IScenarioHost& _host;
        IntrusivePtr<Link> _link;
        IntrusivePtr<ControlClient> _client;

        Vector<ScenarioRunEntry> _entries;
        ScenarioReport _report;
        size_t _index = 0;
        ScenarioPhase _phase = ScenarioPhase::Idle;
        bool _cancel = false;

        uint64_t _requestId = 0;  // of the reply the runner waits for
        String _request;
        String _reply;
        bool _hasReply = false;
        JsonTape _replyTape;

        // The scenario under way
        size_t _step = 0;
        uint64_t _logMark = 0;
        uint64_t _framesAtStart = 0;
        std::chrono::steady_clock::time_point _startTime;
        String _personScene;  // what was open before the header's scene; empty when the header names none
        ScenarioVersionTracker _versions;

        // The line under way
        JsonTape _expectTape;
        JsonView _expect;
        String _lineReply;
        JsonTape _lineTape;
        JsonView _lineResult;
        Optional<ControlError> _lineError;
        Vector<String> _events;
        bool _eventMatched = false;
        uint32_t _eventFramesLeft = 0;
        uint32_t _withinFramesLeft = 0;
        ControlService::PublishObserverId _observer = ControlService::kNoPublishObserver;
    };

}  // namespace BECore
