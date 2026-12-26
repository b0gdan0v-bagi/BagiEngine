#include "ScenarioRunner.h"

#include <BECore/Control/ControlJobs.h>
#include <BECore/Control/ControlLog.h>
#include <BECore/Control/JsonViewOps.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/File/File.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/Renderer/Shader/ShaderCache.h>
#include <BECore/Scenario/ScenarioHost.h>
#include <BECore/Time/FrameWake.h>
#include <BECore/Utils/Base64.h>
#include <BECore/Widgets/EditorDocuments.h>
#include <cmath>

namespace BECore {

    static_assert(ScenarioLimits::kMaxLineBytes < ControlService::kMaxRequestBytes);

    namespace {

        constexpr StringView kClientName = "scenario";
        constexpr StringView kFrameHook = "scenario runner";
        constexpr StringView kOneFrame = R"({"frames":1,"dt":0.016666666666666666})";
        constexpr uint32_t kHeaderLine = 1;
        constexpr size_t kEventsKept = 3;
        constexpr size_t kScriptErrorsShown = 3;

        /// Below the part of a frame that a rounding of the division can add
        constexpr double kFrameRounding = 1e-6;

        uint32_t FramesOf(double seconds) {
            return static_cast<uint32_t>(std::ceil(std::min(seconds, ScenarioLimits::kMaxWithinSeconds) / kDefaultStepSeconds - kFrameRounding));
        }

        JsonView MemberOf(JsonView object, StringView name) {
            return object.Find(name).value_or(JsonView{});
        }

        String TextOf(JsonView value) {
            String text;
            value.ReadText(text);
            return text;
        }

        String ErrorText(const ControlError& error) {
            return CutScenarioText("{}: {}"_format(error.code, error.message));
        }

        /// `{"path": <path of the scenario's folder>}`, the params of a `state_load`
        String StateParams(StringView folder, StringView path) {
            String params;
            JsonWriter writer(params);
            writer.BeginObject();
            writer.Member("path", StringView("{}/{}"_format(folder, path)));
            writer.EndObject();
            return params;
        }

        /// The log lines of @p level and above since @p mark, `[level] first line`
        Vector<String> LogLinesSince(const ControlLog& log, uint64_t mark, LogLevel level) {
            const ControlLog::Since since = log.ReadSince(mark, level, ControlLog::kMaxLogSinceLines);
            Vector<String> lines;
            for (const LogRecord* record : since.lines) {
                const StringView message(record->message.data(), record->message.size());
                lines.push_back(CutScenarioText("[{}] {}"_format(EnumUtils<LogLevel>::ToString(record->level), message.substr(0, message.find_first_of("\r\n")))));
            }
            // What the history has lost may have been anything, so it is no clean run
            if (since.dropped > 0) {
                lines.push_back("{} line(s) were dropped from the history of the log"_format(since.dropped));
            }
            return lines;
        }

    }  // namespace

    ScenarioRunner::ScenarioRunner(ControlService& service, IScenarioHost& host) : _service(service), _host(host), _link(New<Link>()), _client(service.OpenLocalClient(kClientName)) {
        _link->runner = this;
        service.SetFrameEndHook(kFrameHook, [link = _link] {
            ++link->frames;
            if (link->runner != nullptr) {
                link->runner->OnFrameEnd();
            }
        });
    }

    ScenarioRunner::~ScenarioRunner() {
        StopListening();
        _link->runner = nullptr;
    }

    std::expected<void, ControlError> ScenarioRunner::Start(Vector<ScenarioRunEntry> entries, bool updateReferences) {
        if (!_host.IsEditorRunMode()) {
            return std::unexpected(MakeControlError(EditorControlErrors::kNotEditor, "scenarios are played in the Editor run mode"));
        }
        if (IsRunning()) {
            return std::unexpected(MakeControlError(ScenarioErrors::kBusy, "a run of scenarios is under way"));
        }
        if (_host.IsPlayRunning()) {
            return std::unexpected(MakeControlError(ScenarioErrors::kPlaying, "a Play is running: stop it first"));
        }
        _entries = std::move(entries);
        _report = {};
        _index = 0;
        _cancel = false;
        _updateReferences = updateReferences;
        _pictureFolder.clear();
        _phase = _entries.empty() ? ScenarioPhase::Idle : ScenarioPhase::Begin;
        WakeMainLoop();  // a loop that waits for events would not come to BeforeDrain()
        return {};
    }

    void ScenarioRunner::Cancel() {
        _cancel = IsRunning();
    }

    ScenarioProgress ScenarioRunner::GetProgress() const {
        ScenarioProgress progress{_index, _entries.size()};
        if (_index < _entries.size()) {
            progress.step = _step;
            progress.stepCount = _entries[_index].scenario.steps.size();
        }
        return progress;
    }

    size_t ScenarioRunner::CountEnded() const {
        // The last one of the report is under way until the runner has moved past it
        return IsRunning() ? std::min(_index, _report.scenarios.size()) : _report.scenarios.size();
    }

    void ScenarioRunner::BeforeDrain() {
        ProcessReply();
        // A file that cannot be played ends at once, so the next one starts in the same frame
        while (_phase == ScenarioPhase::Begin) {
            Begin();
        }
    }

    void ScenarioRunner::AfterDrain() {
        ProcessReply();
    }

    void ScenarioRunner::Begin() {
        if (_cancel) {
            _report.cancelled = true;
            EndRun();
            return;
        }
        _report.scenarios.emplace_back().name = Entry().name;
        _framesAtStart = _link->frames;
        _startTime = std::chrono::steady_clock::now();
        _logMark = _service.GetScriptErrorMark();
        _step = 0;
        _versions = {};
        _personScene.clear();
        _worstFrameLine = 0;

        if (!Entry().refusal.empty()) {
            Fail({.expectation = "file", .expected = "a scenario the engine can play", .actual = Entry().refusal});
            FinishScenario();
            return;
        }
        // The person may have pressed Play since the run started: the run must not end their game
        if (_host.IsPlayRunning()) {
            FailRun("play", "play", "no Play running", "a Play is running");
            _cancel = true;
            FinishScenario();
            return;
        }
        _host.ClearTestValues();
        if (const Optional<String>& scene = Entry().scenario.header.scene) {
            _personScene = _host.GetOpenScene();
            if (!_host.OpenScene(*scene)) {
                FailRun("play", "scene", *scene, "there is no scene of that name");
                PostStop();
                return;
            }
        }
        Post(ScenarioPhase::Play, "play", R"({"paused":true})");
    }

    void ScenarioRunner::Post(ScenarioPhase phase, StringView method, StringView params) {
        _phase = phase;
        _request.clear();
        JsonWriter writer(_request);
        writer.BeginObject();
        writer.Member("id", ++_requestId);
        writer.Member("method", method);
        if (!params.empty()) {
            writer.Key("params");
            writer.Raw(params);
        }
        writer.EndObject();
        _service.Post(
            _request,
            [link = _link, id = _requestId](const String& text) {
                if (link->runner != nullptr) {
                    link->runner->OnReply(id, text);
                }
            },
            _client);
    }

    void ScenarioRunner::OnReply(uint64_t id, const String& text) {
        if (id == _requestId) {
            _reply = text;
            _hasReply = true;
        }
    }

    void ScenarioRunner::ProcessReply() {
        if (!_hasReply) {
            return;
        }
        _hasReply = false;
        if (_phase == ScenarioPhase::Stop) {
            OnStopReply();
            return;
        }
        if (!_replyTape.Parse(_reply)) {
            FailRun("play", "answer", "JSON", CutScenarioText(_reply));
            PostStop();
            return;
        }
        const JsonView response(_replyTape, 0);
        const JsonView result = MemberOf(response, "result");
        Optional<ControlError> error;
        if (!MemberOf(response, "ok").AsBool().value_or(false)) {
            const JsonView failed = MemberOf(response, "error");
            error = ControlError{TextOf(MemberOf(failed, "code")), TextOf(MemberOf(failed, "message"))};
        }

        // Nobody but the person ends a Play a scenario runs, so their Stop ends the run
        if (_phase != ScenarioPhase::Play && !_host.IsPlayRunning()) {
            _cancel = true;
            FailRun("play", "play", "the Play running", "it was stopped");
            PostStop();
            return;
        }

        const ControlError* const failure = error ? &*error : nullptr;
        switch (_phase) {
            case ScenarioPhase::Play:
            case ScenarioPhase::FirstStep:
            case ScenarioPhase::LoadState:
            case ScenarioPhase::CheckApp:
                OnSetupReply(result, failure);
                return;
            case ScenarioPhase::Line:
                // Kept apart from the replies of the frames that may follow: the line is judged on its own answer
                _lineReply = _reply;
                if (!_lineTape.Parse(_lineReply)) {
                    return;  // the text parsed a moment ago
                }
                _lineResult = failure != nullptr ? JsonView{} : MemberOf(JsonView(_lineTape, 0), "result");
                _lineError = std::move(error);
                if (CheckScriptErrors(result)) {
                    ContinueLine();
                }
                return;
            case ScenarioPhase::EventStep:
            case ScenarioPhase::WithinStep:
                if (failure != nullptr) {
                    FailLine("step", "a frame", ErrorText(*failure), _step);
                    PostStop();
                } else if (CheckScriptErrors(result)) {
                    if (_phase == ScenarioPhase::EventStep) {
                        ContinueLine();
                    } else {
                        PostLine();
                    }
                }
                return;
            case ScenarioPhase::Idle:
            case ScenarioPhase::Begin:
            case ScenarioPhase::Stop:
                return;
        }
    }

    void ScenarioRunner::OnSetupReply(JsonView result, const ControlError* error) {
        const ScenarioHeader& header = Entry().scenario.header;
        if (_cancel) {
            FailCancelled();
            PostStop();
            return;
        }
        if (_phase == ScenarioPhase::Play) {
            if (error != nullptr) {
                FailRun("play", "play", "the Play starts", ErrorText(*error));
                PostStop();
                return;
            }
            // An app that plays a scene of its own has left the header's: it is opened again, inside the Play
            if (header.scene && _host.GetOpenScene() != *header.scene && !_host.OpenScene(*header.scene)) {
                FailRun("play", "scene", *header.scene, "there is no scene of that name");
                PostStop();
                return;
            }
            Post(ScenarioPhase::FirstStep, "step", kOneFrame);
            return;
        }
        if (_phase == ScenarioPhase::FirstStep) {
            if (error != nullptr) {
                FailRun("step", "step", "a frame", ErrorText(*error));
            } else if (_service.HasScriptErrorsSince(_logMark)) {
                FailRun("play", "scriptErrors", "the app starts with no script error", "a script failed");
            } else if (header.state) {
                Post(ScenarioPhase::LoadState, "state_load", StateParams(Entry().folder, *header.state));
                return;
            } else {
                Post(ScenarioPhase::CheckApp, "list_apps");
                return;
            }
            PostStop();
            return;
        }
        if (_phase == ScenarioPhase::LoadState) {
            if (error != nullptr) {
                FailRun("state_load", "state", *header.state, ErrorText(*error));
            } else if (_service.HasScriptErrorsSince(_logMark)) {
                FailRun("state_load", "scriptErrors", "the state loads with no script error", "a script failed");
            } else {
                Post(ScenarioPhase::CheckApp, "list_apps");
                return;
            }
            PostStop();
            return;
        }
        const String active = TextOf(MemberOf(result, "active"));
        if (error != nullptr || active != header.app) {
            FailRun("list_apps", "app", header.app, error != nullptr ? ErrorText(*error) : (active.empty() ? String("no app is active") : active));
            PostStop();
            return;
        }
        StartLine();
    }

    void ScenarioRunner::StartLine() {
        const Vector<ScenarioStep>& steps = Entry().scenario.steps;
        if (_cancel) {
            FailCancelled();
            PostStop();
            return;
        }
        if (_step == steps.size()) {
            PostStop();
            return;
        }
        const ScenarioStep& step = steps[_step];
        _expect = {};
        if (!step.expect.empty() && _expectTape.Parse(step.expect)) {
            _expect = JsonView(_expectTape, 0);
        }
        _lineError.reset();
        _events.clear();
        _eventMatched = false;
        _eventFramesLeft = 0;
        _withinFramesLeft = step.within ? FramesOf(*step.within) : 0;

        if (step.within) {
            const Vector<ControlMethodListing> methods = _service.GetMethods();
            for (const ControlMethodListing& method : methods) {
                if (method.name == step.method && (method.info == nullptr || !method.info->quiet)) {
                    FailLine("within", "a method that only reads, which can be called again", "'{}' acts"_format(step.method), _step);
                    PostStop();
                    return;
                }
            }
        }
        if (const JsonView event = MemberOf(_expect, "event"); event.IsValid()) {
            _eventFramesLeft = FramesOf(MemberOf(event, "timeout").AsDouble().value_or(kDefaultScenarioEventSeconds));
            _observer = _service.AddPublishObserver([link = _link](StringView name, JsonView data) {
                if (link->runner != nullptr) {
                    link->runner->OnPublish(name, data);
                }
            });
        }
        PostLine();
    }

    void ScenarioRunner::PostLine() {
        const ScenarioStep& step = Entry().scenario.steps[_step];
        if (step.method == "state_load") {
            JsonTape tape;
            String path;
            if (tape.Parse(step.params) && MemberOf(JsonView(tape, 0), "path").ReadText(path)) {
                Post(ScenarioPhase::Line, step.method, StateParams(Entry().folder, path));
                return;
            }
        }
        Post(ScenarioPhase::Line, step.method, step.params);
    }

    void ScenarioRunner::OnPublish(StringView event, JsonView data) {
        String push;
        {
            JsonWriter writer(push);
            writer.BeginObject();
            writer.Key("data");
            WriteJson(writer, data);
            writer.Member("event", event);
            writer.EndObject();
        }
        JsonTape tape;
        const bool matches = !_eventMatched && tape.Parse(push) && MatchScenarioEvent(MemberOf(_expect, "event"), JsonView(tape, 0));
        _eventMatched = _eventMatched || matches;
        // One match is enough; the others are kept only to say in a failure what did arrive
        if (matches || _events.size() < kEventsKept) {
            _events.push_back(std::move(push));
        }
    }

    bool ScenarioRunner::CheckScriptErrors(JsonView result) {
        const JsonView errors = MemberOf(result, "scriptErrors");
        if (errors.Size() == 0 || MemberOf(_expect, "error").IsValid()) {
            return true;
        }
        String text;
        size_t shown = 0;
        for (const JsonView line : errors.Items()) {
            if (shown++ == kScriptErrorsShown) {
                break;
            }
            if (!text.empty()) {
                text += "\n    ";
            }
            text += CutScenarioText(TextOf(line));
        }
        FailLine("scriptErrors", "no script error", text, _step);
        PostStop();
        return false;
    }

    void ScenarioRunner::ContinueLine() {
        if (_observer != ControlService::kNoPublishObserver && !_eventMatched && _eventFramesLeft > 0 && !_cancel) {
            --_eventFramesLeft;
            Post(ScenarioPhase::EventStep, "step", kOneFrame);
            return;
        }
        JudgeLine();
    }

    void ScenarioRunner::JudgeLine() {
        ScenarioOutcome outcome;
        outcome.result = _lineResult;
        outcome.error = _lineError ? &*_lineError : nullptr;
        // A copy: a line that is tried again measures its step from the line before it, not from its own last try
        ScenarioVersionTracker versions = _versions;
        if (!_lineError) {
            outcome.versionStep = versions.StepOf(_lineResult);
        }
        outcome.events = _events;
        const Optional<ScenarioReferenceCheck> picture = CheckPicture();
        outcome.reference = picture ? &*picture : nullptr;
        if (const Optional<ScenarioFailure> failure = JudgeScenarioExpect(_expect, outcome)) {
            const bool awaitsEvent = _observer != ControlService::kNoPublishObserver && !_eventMatched && _eventFramesLeft > 0;
            if (_cancel && (_withinFramesLeft > 0 || awaitsEvent)) {
                FailCancelled();  // the line had time left: it did not fail, the run ended
            } else if (_withinFramesLeft > 0) {
                --_withinFramesLeft;
                Post(ScenarioPhase::WithinStep, "step", kOneFrame);
                return;
            } else {
                FailLine(failure->expectation, failure->expected, failure->actual, _step);
            }
            PostStop();
            return;
        }
        _versions = versions;
        StopListening();
        ++_step;
        StartLine();
    }

    void ScenarioRunner::StopListening() {
        _service.RemovePublishObserver(_observer);
        _observer = ControlService::kNoPublishObserver;
    }

    void ScenarioRunner::PostStop() {
        StopListening();
        Post(ScenarioPhase::Stop, "stop");
    }

    void ScenarioRunner::OnStopReply() {
        if (!_personScene.empty() && !_host.OpenScene(_personScene)) {
            LOG_WARNING("[Scenario] The scene '{}' that was open before the run is gone", _personScene);
        }
        if (!Result().failure) {
            JudgeLog();
        }
        if (!Result().failure) {
            JudgeFrameTime();
        }
        FinishScenario();
    }

    void ScenarioRunner::JudgeLog() {
        LogEvent::Flush();
        const Vector<String> problems = LogLinesSince(_service.Log(), _logMark, LogLevel::Warning);
        const Vector<String> errors = LogLinesSince(_service.Log(), _logMark, LogLevel::Error);
        ScenarioOutcome outcome;
        outcome.logProblems = problems;
        outcome.logErrors = errors;
        const Vector<ScenarioStep>& steps = Entry().scenario.steps;
        JsonTape tape;
        JsonTape asked;
        for (size_t i = 0; i < steps.size(); ++i) {
            if (steps[i].expect.empty() || !tape.Parse(steps[i].expect)) {
                continue;
            }
            for (const StringView flag : {StringView("logClean"), StringView("logNoErrors")}) {
                if (!MemberOf(JsonView(tape, 0), flag).AsBool().value_or(false)) {
                    continue;
                }
                const String only = "{{\"{}\":true}}"_format(flag);
                if (!asked.Parse(only)) {
                    continue;
                }
                if (const Optional<ScenarioFailure> failure = JudgeScenarioExpect(JsonView(asked, 0), outcome)) {
                    FailLine(failure->expectation, failure->expected, failure->actual, i);
                    return;
                }
            }
        }
    }

    void ScenarioRunner::OnFrameEnd() {
        if (_phase != ScenarioPhase::Line && _phase != ScenarioPhase::EventStep && _phase != ScenarioPhase::WithinStep) {
            return;
        }
        if (const Optional<double> ms = _host.GetLastGameFrameMs(); ms && *ms > Result().worstFrameMs) {
            Result().worstFrameMs = *ms;
            _worstFrameLine = Entry().scenario.steps[_step].line;
        }
    }

    void ScenarioRunner::JudgeFrameTime() {
        const Optional<double>& limit = Entry().scenario.header.maxFrameMs;
        if (limit && Result().worstFrameMs > *limit) {
            FailRun("step", "maxFrameMs", "no frame above {} ms"_format(*limit), "{} ms at line {}"_format(Result().worstFrameMs, _worstFrameLine));
        }
    }

    Optional<ScenarioReferenceCheck> ScenarioRunner::CheckPicture() {
        const ScenarioStep& step = Entry().scenario.steps[_step];
        if (_lineError || (step.method != "screenshot" && step.method != "viewport_screenshot")) {
            return std::nullopt;
        }
        const JsonView wanted = MemberOf(_expect, "reference");
        Vector<uint8_t> png;
        const bool decoded = Base64Decode(TextOf(MemberOf(_lineResult, "png_base64")), png) && !png.empty();
        if (_pictureFolder.empty()) {
            if (const String base = _host.GetPictureFolder(); !base.empty()) {
                _pictureFolder = "{}/{}"_format(base, ShaderCache::UniqueName());
            }
        }
        const String stem = "{}/{}/line{}"_format(_pictureFolder, Entry().name, step.line);
        ScenarioReferenceFiles files;
        files.actualPath = "{}.png"_format(stem);
        files.diffPath = "{}.diff.png"_format(stem);
        const bool written = decoded && !_pictureFolder.empty() && WriteFileAtomically(files.actualPath, Span<const uint8_t>(png.data(), png.size()), WriteDurability::Flushed);
        // A line that is tried again takes its picture again, into the same file
        if (Vector<String>& pictures = Result().pictures; written && eastl::find(pictures.begin(), pictures.end(), files.actualPath) == pictures.end()) {
            pictures.push_back(files.actualPath);
        }
        if (!wanted.IsValid()) {
            return std::nullopt;
        }
        if (!decoded) {
            return ScenarioReferenceCheck{false, "a picture in the answer", "none"};
        }
        const ScenarioReference reference = ReadScenarioReference(wanted);
        const String& writeFolder = Entry().writeFolder.empty() ? Entry().folder : Entry().writeFolder;
        files.updatedPath = "{}/{}"_format(writeFolder, reference.png);
        for (const String& folder : {writeFolder, Entry().folder}) {
            if (const String path = "{}/{}"_format(folder, reference.png); GetFileInfo(path)) {
                files.reference = path;
                break;
            }
        }
        ScenarioReferenceResult result = CheckScenarioReference(_codec, reference, files, {png.data(), png.size()}, _updateReferences);
        if (result.updated) {
            Result().updatedReferences.push_back(files.updatedPath);
        }
        return std::move(result.check);
    }

    void ScenarioRunner::FinishScenario() {
        ScenarioResult& result = Result();
        result.passed = !result.failure;
        result.frames = _link->frames - _framesAtStart;
        result.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - _startTime).count();
        if (!result.passed) {
            LogEvent::Flush();
            Vector<String> errors = LogLinesSince(_service.Log(), _logMark, LogLevel::Error);
            errors.resize(std::min(errors.size(), kScenarioLogLinesShown));
            result.logErrors = std::move(errors);
        }
        ++_index;
        _report.cancelled = _cancel;
        if (_cancel || _index == _entries.size()) {
            EndRun();
        } else {
            _phase = ScenarioPhase::Begin;
            WakeMainLoop();  // nothing is posted until the next BeforeDrain()
        }
    }

    void ScenarioRunner::EndRun() {
        _phase = ScenarioPhase::Idle;
        // The service polls jobs at the end of a frame, and the manual clock runs none after the last `stop`
        _service.Jobs().Poll();
    }

    void ScenarioRunner::Fail(ScenarioLineReport failure) {
        // The first failure is the cause; what follows it on the way out is not
        if (!Result().failure) {
            Result().failure = std::move(failure);
        }
    }

    void ScenarioRunner::FailRun(StringView method, StringView expectation, StringView expected, StringView actual) {
        Fail({.line = kHeaderLine,
              .method = String(method.begin(), method.end()),
              .expectation = String(expectation.begin(), expectation.end()),
              .expected = CutScenarioText(expected),
              .actual = String(actual.begin(), actual.end())});
    }

    void ScenarioRunner::FailLine(StringView expectation, StringView expected, StringView actual, uint32_t stepIndex) {
        const ScenarioStep& step = Entry().scenario.steps[stepIndex];
        Fail({.line = step.line,
              .method = step.method,
              .params = CutScenarioText(step.params),
              .expectation = String(expectation.begin(), expectation.end()),
              .expected = String(expected.begin(), expected.end()),
              .actual = String(actual.begin(), actual.end()),
              .error = _lineError && stepIndex == _step ? ErrorText(*_lineError) : String()});
    }

    void ScenarioRunner::FailCancelled() {
        Fail({.expectation = "cancelled", .actual = "the run was cancelled"});
    }

}  // namespace BECore
