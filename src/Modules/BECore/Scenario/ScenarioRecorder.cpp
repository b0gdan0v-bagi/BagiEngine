#include "ScenarioRecorder.h"

#include <BECore/Control/ControlBuiltins.h>
#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonViewOps.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/InputMap.h>
#include <BECore/Input/UIInput.h>
#include <BECore/Scenario/ScenarioExpect.h>
#include <BECore/Scenario/ScenarioHost.h>
#include <BECore/Scenario/ScenarioRunner.h>  // ScenarioErrors
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Time/FrameWake.h>
#include <BECore/Time/PlayPause.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/UI/UICanvasWalk.h>
#include <BECore/UI/UISliderComponent.h>
#include <BECore/UI/UITextFieldComponent.h>
#include <BECore/Widgets/EditorDocuments.h>
#include <EASTL/algorithm.h>
#include <SDL3/SDL_keyboard.h>
#include <SDL3/SDL_mouse.h>
#include <cmath>

namespace BECore {

    namespace {

        constexpr StringView kClientName = "scenario recorder";
        constexpr StringView kFrameHook = "scenario recorder";

        /// The calls of a client that are written down: what a scenario may call that changes the app
        constexpr StringView kRecordedCalls[] = {"click_at", "drag_at", "wheel_at",    "key_down", "key_up",         "mouse_move", "input_action", "input_play", "ui_click",
                                                 "ui_type",  "ui_back", "scene_click", "walk_to",  "perform_action", "set_state",  "reset",        "set_window"};
        /// The calls that run frames of their own, which their replay runs again: the recording writes no `step` for them
        constexpr StringView kSteppingMethods[] = {"input_play", "walk_to"};

        /// A press that moved less than this far, in output pixels, is a click
        constexpr float kDragSlop = 6.0f;
        /// Movements of the mouse this far apart, in seconds, share a line, so that a long look does not fill the file
        constexpr double kLookWindowSeconds = 4.0 * kDefaultStepSeconds;
        constexpr size_t kMaxTypedBytes = 4096;
        /// Below the line limit of a scenario with room for the rest of the line
        constexpr size_t kMaxParamsBytes = ScenarioLimits::kMaxLineBytes / 2;
        /// The last gap and the closing `status` line
        constexpr size_t kClosingSteps = 8;
        constexpr size_t kMaxCandidates = 16;

        bool IsRecordedCall(StringView method) {
            return eastl::find(eastl::begin(kRecordedCalls), eastl::end(kRecordedCalls), method) != eastl::end(kRecordedCalls);
        }

        /// The `button` of a click, empty for the left one; nothing for a button the methods do not take
        Optional<StringView> ButtonName(uint8_t button) {
            if (button == SDL_BUTTON_LEFT) {
                return StringView();
            }
            if (button == SDL_BUTTON_RIGHT) {
                return StringView("right");
            }
            if (button == SDL_BUTTON_MIDDLE) {
                return StringView("middle");
            }
            return std::nullopt;
        }

        /// Two decimals: what a person can aim at, and short in the file
        double Rounded(float value) {
            return std::round(static_cast<double>(value) * 100.0) / 100.0;
        }

        template <class Write>
        String ParamsOf(Write&& write) {
            String params;
            JsonWriter writer(params);
            writer.BeginObject();
            write(writer);
            writer.EndObject();
            return params;
        }

        /// The name `ui_type` takes for a key of a text field; empty for a key it has no name for (a letter arrives as text)
        StringView TypedKeyName(SDL_Keycode key, SDL_Keymod mod) {
            const bool shift = (mod & SDL_KMOD_SHIFT) != 0;
            switch (key) {
                case SDLK_BACKSPACE:
                    return "Backspace";
                case SDLK_DELETE:
                    return "Delete";
                case SDLK_LEFT:
                    return shift ? "Shift+Left" : "Left";
                case SDLK_RIGHT:
                    return shift ? "Shift+Right" : "Right";
                case SDLK_HOME:
                    return shift ? "Shift+Home" : "Home";
                case SDLK_END:
                    return shift ? "Shift+End" : "End";
                case SDLK_RETURN:
                case SDLK_KP_ENTER:
                    return "Enter";
                case SDLK_ESCAPE:
                    return "Escape";
                case SDLK_A:
                    return (mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI)) != 0 ? "SelectAll" : "";
                default:
                    return "";
            }
        }

        void CountNamed(const UIElement& element, PoolString name, size_t& count) {
            if (element.name == name) {
                ++count;
            }
            for (const auto& child : element.GetShownChildren()) {
                CountNamed(*child, name, count);
            }
        }

        /// Whether `ui_click`, which presses the middle of an element, does what a press anywhere on @p element did
        bool ActsAtAnyPoint(const UIElement& element) {
            return element.IsInteractive() && !element.name.Empty() && !element.HoldsPointer() && element.GetComponent<UISliderComponent>() == nullptr &&
                   element.GetComponent<UITextFieldComponent>() == nullptr;
        }

    }  // namespace

    ScenarioRecorder::ScenarioRecorder(ControlService& service, IScenarioHost& host, Writer writer)
        : _service(service), _host(host), _writer(std::move(writer)), _link(New<Link>()), _client(service.OpenLocalClient(kClientName)) {
        _link->recorder = this;
        service.SetFrameEndHook(kFrameHook, [link = _link] {
            if (link->recorder != nullptr) {
                link->recorder->OnFrameEnd();
            }
        });
    }

    ScenarioRecorder::~ScenarioRecorder() {
        if (_recording) {
            Detach();
        }
        _link->recorder = nullptr;
    }

    std::expected<void, ControlError> ScenarioRecorder::Start(StringView name) {
        if (_uiInput == nullptr || _keys == nullptr) {
            return std::unexpected(MakeControlError(ControlErrors::kInternalError, "there is no input to record"));
        }
        if (!_host.IsEditorRunMode()) {
            return std::unexpected(MakeControlError(EditorControlErrors::kNotEditor, "a scenario is recorded in the Editor run mode"));
        }
        if (_recording) {
            return std::unexpected(MakeControlError(ScenarioErrors::kBusy, "a recording is under way"));
        }
        if (_host.IsPlayRunning()) {
            return std::unexpected(MakeControlError(ScenarioErrors::kPlaying, "a Play is running: stop it first"));
        }
        _recording = true;
        _playConfirmed = false;
        _started = false;
        _full = false;
        _name.assign(name.begin(), name.end());
        _scene.clear();
        _app.clear();
        _steps.clear();
        _pendingSeconds = 0.0;
        _presses.clear();
        _candidates.clear();
        _heldKeys.clear();
        _textLine.reset();
        _lookLine.reset();
        // A replay starts from the same place: the runner empties the same values
        _host.ClearTestValues();
        _uiInput->SetObserver(this);
        _keys->SetObserver(this);
        _service.SetCallObserver(this);
        // Not paused, since the person plays in real time; the manual clock is a pause that cannot be released
        Post("play", _service.IsManualClock() ? "" : R"({"paused":false})", &ScenarioRecorder::OnPlayReply);
        WakeMainLoop();
        return {};
    }

    std::expected<void, ControlError> ScenarioRecorder::Stop() {
        if (!_recording) {
            return std::unexpected(MakeControlError(ScenarioRecorderErrors::kNotRecording, "no recording is under way"));
        }
        return Finish(true);
    }

    std::expected<void, ControlError> ScenarioRecorder::Finish(bool stopsPlay) {
        std::expected<void, ControlError> result;
        if (_app.empty()) {
            result = std::unexpected(MakeControlError(ScenarioRecorderErrors::kNotStarted, "the app had not started yet, nothing is written"));
        } else {
            FlushGap();
            ScenarioStep& closing = _steps.emplace_back();
            closing.method = "status";
            closing.expect = R"({"logNoErrors":true})";

            Scenario scenario;
            scenario.header.app = _app;
            if (!_scene.empty()) {
                scenario.header.scene = _scene;
            }
            scenario.steps = std::move(_steps);
            result = _writer(StringView(_name), StringView(WriteScenario(scenario)));
        }
        if (result) {
            LOG_INFO("[Scenario] Recorded the scenario '{}'", _name);
        } else {
            LOG_WARNING("[Scenario] The recording '{}' was not written: {}", _name, result.error().message);
        }
        NoteOutcome(result ? StringView() : StringView(result.error().message));
        Detach();
        if (stopsPlay) {
            Post("stop", "", &ScenarioRecorder::OnStopReply);
        }
        return result;
    }

    void ScenarioRecorder::NoteOutcome(StringView error) {
        ++_outcome.serial;
        _outcome.name = _name;
        _outcome.error.assign(error.begin(), error.end());
    }

    void ScenarioRecorder::Detach() {
        _uiInput->SetObserver(nullptr);
        _keys->SetObserver(nullptr);
        _service.SetCallObserver(nullptr);
        _recording = false;
        _name.clear();
        _steps.clear();
    }

    void ScenarioRecorder::Post(StringView method, StringView params, void (ScenarioRecorder::*onReply)(StringView)) {
        String request;
        JsonWriter writer(request);
        writer.BeginObject();
        writer.Member("id", ++_requestId);
        writer.Member("method", method);
        if (!params.empty()) {
            writer.Key("params");
            writer.Raw(params);
        }
        writer.EndObject();
        _service.Post(
            request,
            [link = _link, onReply](const String& text) {
                if (link->recorder != nullptr) {
                    (link->recorder->*onReply)(StringView(text));
                }
            },
            _client);
    }

    void ScenarioRecorder::OnPlayReply(StringView text) {
        JsonTape tape;
        if (!_recording || !tape.Parse(text)) {
            return;
        }
        const JsonView response(tape, 0);
        if (response.Find("ok").value_or(JsonView{}).AsBool().value_or(false)) {
            // Not before the Play: an app may show a scene of its own, and the runner opens the header's one again after `play`
            _playConfirmed = true;
            _scene = _host.GetOpenScene();
            return;
        }
        String message;
        response.Find("error").value_or(JsonView{}).Find("message").value_or(JsonView{}).ReadText(message);
        LOG_WARNING("[Scenario] The recording '{}' did not start: {}", _name, message);
        NoteOutcome(message);
        Detach();
    }

    void ScenarioRecorder::OnAppsReply(StringView text) {
        JsonTape tape;
        if (!_recording || !tape.Parse(text)) {
            return;
        }
        const JsonView result = JsonView(tape, 0).Find("result").value_or(JsonView{});
        result.Find("active").value_or(JsonView{}).ReadText(_app);
    }

    void ScenarioRecorder::OnFrameEnd() {
        if (!_recording) {
            return;
        }
        if (_playConfirmed && !_host.IsPlayRunning()) {
            // The person's Stop ends the recording; what was played is kept, and before the first frame there is nothing
            static_cast<void>(Finish(false));
            return;
        }
        const double seconds = _host.GetFrameSeconds();
        if (!_started) {
            // The frame that starts the app is the one the runner makes before the first line
            if (_host.IsPlayRunning() && seconds > 0.0) {
                _started = true;
                _pendingSeconds = 0.0;
                Post("list_apps", "", &ScenarioRecorder::OnAppsReply);
            }
            return;
        }
        _pendingSeconds += seconds;
    }

    bool ScenarioRecorder::IsLastLine(const Optional<size_t>& index) const {
        return index && *index + 1 == _steps.size();
    }

    void ScenarioRecorder::FlushGap() {
        auto frames = static_cast<uint64_t>(std::max(0.0, std::round(_pendingSeconds / kDefaultStepSeconds)));
        _pendingSeconds -= static_cast<double>(frames) * kDefaultStepSeconds;
        if (frames > 0) {
            // A call under way has this time written now, so its answer must not bring it back
            _secondsAtCall = 0.0;
        }
        while (frames > 0 && _steps.size() + 1 < ScenarioLimits::kMaxSteps) {
            const uint64_t taken = std::min<uint64_t>(frames, kMaxStepFrames);
            ScenarioStep& step = _steps.emplace_back();
            step.method = "step";
            step.params = ParamsOf([taken](JsonWriter& writer) { writer.Member("frames", taken); });
            frames -= taken;
        }
    }

    bool ScenarioRecorder::AddLine(StringView method, String params) {
        if (_full) {
            return false;
        }
        if (_steps.size() + kClosingSteps >= ScenarioLimits::kMaxSteps) {
            _full = true;
            LOG_WARNING("[Scenario] The recording '{}' is full at {} lines: what follows is left out", _name, _steps.size());
            return false;
        }
        FlushGap();
        ScenarioStep& step = _steps.emplace_back();
        step.method.assign(method.begin(), method.end());
        step.params = std::move(params);
        return true;
    }

    bool ScenarioRecorder::IsPersonInput() const {
        return _recording && !_service.IsInCall();
    }

    void ScenarioRecorder::OnCallStarted(const ControlCall& call) {
        if (IsRecordedCall(call.GetMethod())) {
            _secondsAtCall = _pendingSeconds;
        }
    }

    void ScenarioRecorder::OnCallAnswered(const ControlCall& call, StringView error) {
        // On the manual clock a `stop` and the next `play` may have no frame between them to see the Play ended
        if (error.empty() && _playConfirmed && StringView(call.GetMethod()) == "stop") {
            static_cast<void>(Finish(false));
            return;
        }
        if (!error.empty() || !IsRecordedCall(call.GetMethod())) {
            return;
        }
        if (eastl::find(eastl::begin(kSteppingMethods), eastl::end(kSteppingMethods), StringView(call.GetMethod())) != eastl::end(kSteppingMethods)) {
            _pendingSeconds = _secondsAtCall;
        }
        String params;
        if (call.Params().IsObject()) {
            JsonWriter writer(params);
            WriteJson(writer, call.Params());
        }
        if (params.size() > kMaxParamsBytes) {
            LOG_WARNING("[Scenario] A '{}' call is too long for a line of a scenario and is left out", call.GetMethod());
            return;
        }
        AddLine(StringView(call.GetMethod()), std::move(params));
    }

    void ScenarioRecorder::CollectCandidates(float outputX, float outputY) {
        _candidates.clear();
        const SceneManager* const scenes = CoreManager::FindSceneManager();
        Scene* const scene = scenes != nullptr ? scenes->GetActiveScene() : nullptr;
        if (scene == nullptr) {
            return;
        }
        struct Canvas {
            PoolString node;
            IntrusivePtr<UICanvasComponent> canvas;
        };
        Vector<Canvas> canvases;
        WalkUICanvases(
            scene->GetRootNode(), [](const SceneNode&) { return false; },
            [&canvases](const SceneNode& node, IntrusivePtr<UICanvasComponent> canvas) {
                if (canvas->IsShown() && canvas->GetLayout().HasLayout()) {
                    canvases.push_back({node.GetName(), std::move(canvas)});
                }
            });
        for (const Canvas& entry : canvases) {
            const UICanvasLayout& layout = entry.canvas->GetLayout();
            const auto [x, y] = layout.OutputToCanvas(outputX, outputY);
            const UIElement* const element = layout.HitTest(x, y);
            if (element == nullptr || !ActsAtAnyPoint(*element) || _candidates.size() >= kMaxCandidates) {
                continue;
            }
            // `ui_click` takes the first of a name, so only a name of one element says which was pressed
            size_t named = 0;
            for (const Canvas& other : canvases) {
                CountNamed(*other.canvas->GetLayout().root, element->name, named);
            }
            if (named == 1) {
                const IUIInputHandler* const handler = entry.canvas.Get();
                _candidates.push_back({handler, element->name, entry.node});
            }
        }
    }

    void ScenarioRecorder::OnPointerPressing(const SDL_MouseButtonEvent& event) {
        if (!IsPersonInput()) {
            return;
        }
        _pressing = {};
        _pressing.which = event.which;
        _pressing.button = event.button;
        _pressing.offOutput = event.x <= kOffTheOutput / 2.0f;
        _pressing.output = {event.x, event.y};
        _pressing.at = _pressing.output;
        const SceneManager* const scenes = CoreManager::FindSceneManager();
        const Scene* const scene = scenes != nullptr ? scenes->GetActiveScene() : nullptr;
        if (scene != nullptr && !_pressing.offOutput) {
            _pressing.inScene = true;
            _pressing.at = {scene->ScreenToSceneX(event.x), scene->ScreenToSceneY(event.y)};
        }
        _candidates.clear();
        if (event.button == SDL_BUTTON_LEFT && !_pressing.offOutput) {
            CollectCandidates(event.x, event.y);
        }
    }

    void ScenarioRecorder::OnPointerPressed(const SDL_MouseButtonEvent& event, const IUIInputHandler* taker) {
        if (!IsPersonInput() || !ButtonName(event.button) || _pressing.which != event.which || _pressing.button != event.button) {
            return;
        }
        for (const Candidate& candidate : _candidates) {
            if (candidate.canvas == taker) {
                _pressing.element = candidate.element;
                _pressing.canvas = candidate.node;
            }
        }
        _presses.push_back(_pressing);
    }

    void ScenarioRecorder::OnPointerMoving(const SDL_MouseMotionEvent& event) {
        if (!IsPersonInput()) {
            return;
        }
        for (Press& press : _presses) {
            if (press.which == event.which && std::hypot(event.x - press.output.x, event.y - press.output.y) > kDragSlop) {
                press.moved = true;
            }
        }
    }

    void ScenarioRecorder::OnPointerReleasing(const SDL_MouseButtonEvent& event) {
        if (!IsPersonInput()) {
            return;
        }
        const auto found = eastl::find_if(_presses.begin(), _presses.end(), [&event](const Press& press) { return press.which == event.which && press.button == event.button; });
        if (found == _presses.end()) {
            return;
        }
        const Press press = *found;
        _presses.erase(found);
        const bool releasedOff = event.x <= kOffTheOutput / 2.0f;
        // The viewport gives a press up by releasing it off the output: nobody clicked
        if (releasedOff && !press.offOutput) {
            return;
        }
        const bool moved = press.moved || std::hypot(event.x - press.output.x, event.y - press.output.y) > kDragSlop;
        const StringView button = *ButtonName(press.button);
        const auto writeButton = [button](JsonWriter& writer) {
            if (!button.empty()) {
                writer.Member("button", button);
            }
        };
        if (moved && !press.offOutput) {
            const Scene* const scene = press.inScene && CoreManager::FindSceneManager() != nullptr ? CoreManager::FindSceneManager()->GetActiveScene() : nullptr;
            const Vec2 to = scene != nullptr ? Vec2{scene->ScreenToSceneX(event.x), scene->ScreenToSceneY(event.y)} : Vec2{event.x, event.y};
            AddLine("drag_at", ParamsOf([&](JsonWriter& writer) {
                        writeButton(writer);
                        if (scene != nullptr) {
                            writer.Member("space", "scene");
                        }
                        writer.Member("toX", Rounded(to.x));
                        writer.Member("toY", Rounded(to.y));
                        writer.Member("x", Rounded(press.at.x));
                        writer.Member("y", Rounded(press.at.y));
                    }));
        } else if (!press.element.Empty()) {
            AddLine("ui_click", ParamsOf([&](JsonWriter& writer) {
                        writer.Member("canvas", press.canvas.ToStringView());
                        writer.Member("name", press.element.ToStringView());
                    }));
        } else {
            AddLine("click_at", ParamsOf([&](JsonWriter& writer) {
                        writeButton(writer);
                        if (press.inScene) {
                            writer.Member("space", "scene");
                        }
                        writer.Member("x", Rounded(press.at.x));
                        writer.Member("y", Rounded(press.at.y));
                    }));
        }
    }

    void ScenarioRecorder::OnWheelTurned(const SDL_MouseWheelEvent& event) {
        if (!IsPersonInput() || (event.x == 0.0f && event.y == 0.0f) || event.mouse_x <= kOffTheOutput / 2.0f) {
            return;
        }
        AddLine("wheel_at", ParamsOf([&event](JsonWriter& writer) {
                    writer.Member("dx", Rounded(event.x));
                    writer.Member("dy", Rounded(event.y));
                    if (event.direction == SDL_MOUSEWHEEL_FLIPPED) {
                        writer.Member("flipped", true);
                    }
                    writer.Member("x", Rounded(event.mouse_x));
                    writer.Member("y", Rounded(event.mouse_y));
                }));
    }

    void ScenarioRecorder::OnKeyDown(SDL_Scancode scancode, bool repeat) {
        if (!IsPersonInput() || repeat || eastl::find(_heldKeys.begin(), _heldKeys.end(), scancode) != _heldKeys.end()) {
            return;
        }
        const StringView name = SDL_GetScancodeName(scancode);
        if (name.empty()) {
            return;
        }
        _heldKeys.push_back(scancode);
        AddLine("key_down", ParamsOf([name](JsonWriter& writer) { writer.Member("key", name); }));
    }

    void ScenarioRecorder::OnKeyUp(SDL_Scancode scancode) {
        const auto held = eastl::find(_heldKeys.begin(), _heldKeys.end(), scancode);
        // A release with no press of its own: the press went to a text field, or came before the recording
        if (!IsPersonInput() || held == _heldKeys.end()) {
            return;
        }
        _heldKeys.erase(held);
        const StringView name = SDL_GetScancodeName(scancode);
        AddLine("key_up", ParamsOf([name](JsonWriter& writer) { writer.Member("key", name); }));
    }

    void ScenarioRecorder::OnTextTyped(StringView utf8) {
        if (!IsPersonInput() || utf8.empty() || utf8.size() > kMaxTypedBytes) {
            return;
        }
        const auto line = [this] { return ParamsOf([this](JsonWriter& writer) { writer.Member("text", StringView(_text)); }); };
        if (IsLastLine(_textLine) && _text.size() + utf8.size() <= kMaxTypedBytes) {
            _text.append(utf8.begin(), utf8.end());
            _steps.back().params = line();
            return;
        }
        _text.assign(utf8.begin(), utf8.end());
        if (AddLine("ui_type", line())) {
            _textLine = _steps.size() - 1;
        }
    }

    void ScenarioRecorder::OnTextKey(SDL_Keycode key, SDL_Keymod mod) {
        const StringView name = TypedKeyName(key, mod);
        if (!IsPersonInput() || name.empty()) {
            return;
        }
        _textLine.reset();
        AddLine("ui_type", ParamsOf([name](JsonWriter& writer) {
                    writer.Key("keys");
                    writer.BeginArray();
                    writer.Value(name);
                    writer.EndArray();
                }));
    }

    void ScenarioRecorder::OnMouseMovement(float dx, float dy) {
        // A look area of the screen adds its movement while its own drag is dispatched, and that drag is written
        if (!IsPersonInput() || _uiInput->GetDispatchSerial() || (dx == 0.0f && dy == 0.0f)) {
            return;
        }
        // With no axis on the mouse the app reads nothing of it
        const auto& axes = _keys->GetAxes();
        if (eastl::none_of(axes.begin(), axes.end(), [this](PoolString axis) { return _keys->IsMouseAxis(axis); })) {
            return;
        }
        const bool grows = IsLastLine(_lookLine) && _pendingSeconds < kLookWindowSeconds;
        _look = grows ? Vec2{_look.x + dx, _look.y + dy} : Vec2{dx, dy};
        String params = ParamsOf([this](JsonWriter& writer) {
            writer.Member("dx", Rounded(_look.x));
            writer.Member("dy", Rounded(_look.y));
        });
        if (grows) {
            _steps.back().params = std::move(params);
            return;
        }
        if (AddLine("mouse_move", std::move(params))) {
            _lookLine = _steps.size() - 1;
        }
    }

}  // namespace BECore
