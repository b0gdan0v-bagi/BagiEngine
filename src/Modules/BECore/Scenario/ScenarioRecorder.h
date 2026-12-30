#pragma once

#include <BECore/Control/ControlCallObserver.h>
#include <BECore/Control/ControlClient.h>
#include <BECore/Control/ControlTypes.h>
#include <BECore/Input/InputObserver.h>
#include <BECore/Math/Vec2.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/RefCounted/RefCounted.h>
#include <BECore/Scenario/ScenarioFile.h>
#include <BECore/Types/Types.h>
#include <expected>

namespace BECore {

    class ControlService;
    class InputMap;
    class IScenarioHost;
    class UIInput;

    /// Why a recording is refused or cannot be ended, beside those of ScenarioErrors
    namespace ScenarioRecorderErrors {
        inline constexpr StringView kNotRecording = "not_recording";
        inline constexpr StringView kNotStarted = "not_started";
    }  // namespace ScenarioRecorderErrors

    /// How the last recording ended, however it did: by Stop(), by the end of its Play or by a Play that did not start
    struct ScenarioRecordingOutcome {
        uint64_t serial = 0;  ///< grows with every recording that ended
        String name;          ///< empty before the first end and after Forget()
        String error;         ///< why nothing was written; empty for a written file

        /// Takes the outcome away once it is stale; the serial stays
        void Forget() {
            name.clear();
            error.clear();
        }
    };

    /**
     * @brief Turns a play session into a scenario the runner plays: it starts a Play, writes down what a person and the clients do in it as calls, and ends it.
     *
     * A person's input is seen at the input doors (IInputObserver), a client's as the control calls it makes (IControlCallObserver), so neither is
     * written twice. The time between two of them becomes `step` lines of game time at 1/60. While it does not record it observes nothing.
     * The rules: `Scenario/CLAUDE.md`, "Recording". Main thread.
     */
    class ScenarioRecorder final : private IInputObserver, private IControlCallObserver {
    public:
        /// Takes the finished recording, the text of a whole scenario file
        using Writer = MoveOnlyFunction<std::expected<void, ControlError>(StringView name, StringView text)>;

        /// @p service and @p host outlive the recorder
        ScenarioRecorder(ControlService& service, IScenarioHost& host, Writer writer);
        ~ScenarioRecorder() override;

        ScenarioRecorder(const ScenarioRecorder&) = delete;
        ScenarioRecorder& operator=(const ScenarioRecorder&) = delete;

        /// The doors a person's input comes through; both outlive the recorder. Without them nothing records
        void SetInputDoors(UIInput& input, InputMap& keys) {
            _uiInput = &input;
            _keys = &keys;
        }

        /// Starts a Play over emptied test values and records it under @p name, which the caller has checked: `not_editor`, `playing`, `busy` while it
        /// records, `internal_error` with no input doors
        [[nodiscard]] std::expected<void, ControlError> Start(StringView name);

        /// Writes the recording and stops the Play: `not_recording`, `not_started` before the app has run a frame (nothing is written), and what the
        /// writer refuses
        [[nodiscard]] std::expected<void, ControlError> Stop();

        [[nodiscard]] bool IsRecording() const {
            return _recording;
        }

        /// Of the recording under way, empty when there is none
        [[nodiscard]] const String& GetName() const {
            return _name;
        }

        [[nodiscard]] const ScenarioRecordingOutcome& GetOutcome() const {
            return _outcome;
        }

        void ForgetOutcome() {
            _outcome.Forget();
        }

    private:
        /// What the frame hook and the reply functions hold: all of them may outlive the recorder, which then is null
        struct Link : RefCounted {
            ScenarioRecorder* recorder = nullptr;
        };

        /// A press whose release has not come yet
        struct Press {
            uint32_t which = 0;
            uint8_t button = 0;
            bool moved = false;
            bool offOutput = false;  ///< a captured cursor: it hits nothing
            Vec2 output;             ///< render output pixels
            Vec2 at;                 ///< what a line says: scene units, or output pixels without a scene
            bool inScene = false;
            PoolString element;  ///< empty when `ui_click` cannot name it
            PoolString canvas;
        };

        /// The element a press may be written as `ui_click` of, by canvas: which of them took the press is known after it
        struct Candidate {
            const IUIInputHandler* canvas = nullptr;
            PoolString element;
            PoolString node;
        };

        void OnPointerPressing(const SDL_MouseButtonEvent& event) override;
        void OnPointerPressed(const SDL_MouseButtonEvent& event, const IUIInputHandler* taker) override;
        void OnPointerReleasing(const SDL_MouseButtonEvent& event) override;
        void OnPointerMoving(const SDL_MouseMotionEvent& event) override;
        void OnWheelTurned(const SDL_MouseWheelEvent& event) override;
        void OnKeyDown(SDL_Scancode scancode, bool repeat) override;
        void OnKeyUp(SDL_Scancode scancode) override;
        void OnTextTyped(StringView utf8) override;
        void OnTextKey(SDL_Keycode key, SDL_Keymod mod) override;
        void OnMouseMovement(float dx, float dy) override;

        void OnCallStarted(const ControlCall& call) override;
        void OnCallAnswered(const ControlCall& call, StringView error) override;

        /// Whether what arrives now is a person's: the input of a call is written as that call
        [[nodiscard]] bool IsPersonInput() const;
        void CollectCandidates(float outputX, float outputY);

        void OnFrameEnd();
        void Post(StringView method, StringView params, void (ScenarioRecorder::*onReply)(StringView));
        void OnPlayReply(StringView text);
        void OnAppsReply(StringView text);
        void OnStopReply(StringView /*text*/) {}

        /// The time since the last line as `step` lines
        void FlushGap();
        /// Appends a line after the time before it; false, and nothing appended, once the file is full
        bool AddLine(StringView method, String params);
        /// Whether the last line is the one of @p index, which a next input of its kind grows
        [[nodiscard]] bool IsLastLine(const Optional<size_t>& index) const;

        std::expected<void, ControlError> Finish(bool stopsPlay);
        /// Sets the outcome of the recording under way, so it comes before Detach()
        void NoteOutcome(StringView error);
        void Detach();

        ControlService& _service;
        IScenarioHost& _host;
        Writer _writer;
        IntrusivePtr<Link> _link;
        IntrusivePtr<ControlClient> _client;
        UIInput* _uiInput = nullptr;
        InputMap* _keys = nullptr;
        uint64_t _requestId = 0;

        bool _recording = false;
        bool _playConfirmed = false;  ///< `play` was answered ok, so the end of that Play ends the recording
        bool _started = false;        ///< the frame that starts the app is past
        bool _full = false;
        String _name;
        ScenarioRecordingOutcome _outcome;
        String _scene;
        String _app;
        Vector<ScenarioStep> _steps;
        double _pendingSeconds = 0.0;  ///< game time since the last line
        double _secondsAtCall = 0.0;

        Vector<Press> _presses;
        Vector<Candidate> _candidates;  ///< of the press that is being dispatched
        Press _pressing;
        Vector<SDL_Scancode> _heldKeys;
        Optional<size_t> _textLine;
        String _text;
        Optional<size_t> _lookLine;
        Vec2 _look;
    };

}  // namespace BECore
