#include "InputControl.h"

#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/InputAnswers.h>
#include <BECore/Input/UIInput.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/UI/UIControl.h>
#include <SDL3/SDL_mouse.h>
#include <cmath>

namespace BECore {

    namespace {

        /// Far beyond any screen; keeps a double from overflowing the float of the event
        constexpr double kMaxClickCoordinate = 1.0e6;

        /// Moves of one drag: enough for a slider or a piece to be followed through the values between the ends
        constexpr int32_t kDragMoves = 8;

        constexpr StringView kSpaceOutput = "output";
        constexpr StringView kSpaceScene = "scene";

        SDL_MouseButtonEvent MakeButtonEvent(float x, float y, uint8_t button, uint32_t which, bool down) {
            SDL_MouseButtonEvent event{};
            event.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
            event.which = which;
            event.button = button;
            event.down = down;
            event.clicks = 1;
            event.x = x;
            event.y = y;
            return event;
        }

        Optional<float> ReadCoordinate(JsonView params, StringView key) {
            const auto number = GetParamNumber(params, key);
            if (!number || !std::isfinite(*number) || std::fabs(*number) > kMaxClickCoordinate) {
                return {};
            }
            return static_cast<float>(*number);
        }

        /// A wheel amount: absent is 0, present has to be finite and not beyond the click range
        Optional<float> ReadWheelAmount(JsonView params, StringView key) {
            if (!FindParam(params, key)) {
                return 0.0f;
            }
            return ReadCoordinate(params, key);
        }

        void HandleWheelAt(ControlCall& call) {
            const JsonView params = call.Params();
            const auto x = ReadCoordinate(params, "x");
            const auto y = ReadCoordinate(params, "y");
            if (!x || !y) {
                call.Fail(ControlErrors::kInvalidParams, "'x' and 'y' have to be finite numbers");
                return;
            }
            const auto dx = ReadWheelAmount(params, "dx");
            const auto dy = ReadWheelAmount(params, "dy");
            if (!dx || !dy) {
                call.Fail(ControlErrors::kInvalidParams, "'dx' and 'dy' have to be finite numbers");
                return;
            }
            if (!FindParam(params, "dx") && !FindParam(params, "dy")) {
                call.Fail(ControlErrors::kInvalidParams, "'dx' or 'dy' is needed: a wheel of nothing is a mistake");
                return;
            }
            bool flipped = false;
            if (FindParam(params, "flipped")) {
                const auto value = GetParamBool(params, "flipped");
                if (!value) {
                    call.Fail(ControlErrors::kInvalidParams, "'flipped' has to be true or false");
                    return;
                }
                flipped = *value;
            }
            const auto which = RequireParamPointer(params);
            if (!which) {
                call.Fail(which.error());
                return;
            }

            InputWheelAnswer answer;
            answer.consumed = WheelOutputPoint(CoreManager::GetUIInput(), *x, *y, *dx, *dy, flipped, *which);
            answer.x = static_cast<double>(*x);
            answer.y = static_cast<double>(*y);
            call.ReplyObject(answer);
        }

        /// How the press of a click or a drag is made: its `space`, `button` and `which`
        struct PressRequest {
            bool sceneSpace = false;
            uint8_t button = 0;
            uint32_t which = kControlPointerId;
        };

        /// Reads the press members and refuses a press while the scenes are edited; nullopt after the call was failed
        Optional<PressRequest> ReadPressRequest(ControlCall& call) {
            const JsonView params = call.Params();
            PressRequest request;
            if (FindParam(params, "space")) {
                const auto space = GetParamString(params, "space");
                if (!space || (*space != kSpaceOutput && *space != kSpaceScene)) {
                    call.Fail(ControlErrors::kInvalidParams, "'space' has to be \"output\" or \"scene\"");
                    return {};
                }
                request.sceneSpace = *space == kSpaceScene;
            }
            const auto button = RequireParamButton(params);
            if (!button) {
                call.Fail(button.error());
                return {};
            }
            const auto which = RequireParamPointer(params);
            if (!which) {
                call.Fail(which.error());
                return {};
            }
            if (FailClickWhileEditing(call)) {
                return {};
            }
            request.button = *button;
            request.which = *which;
            return request;
        }

        /// The output pixel of @p point, which is in scene units when @p sceneSpace; nullopt after the call was failed with `no_scene`
        Optional<Vec2> ToOutputPoint(ControlCall& call, Vec2 point, bool sceneSpace) {
            if (!sceneSpace) {
                return point;
            }
            const Scene* scene = CoreManager::GetSceneManager().GetActiveScene();
            if (scene == nullptr) {
                call.Fail(UIControlErrors::kNoScene, "there is no active scene");
                return {};
            }
            const Rect output = scene->GetViewTransform().ToOutput(point.x, point.y, 0.0f, 0.0f);
            return Vec2{output.x, output.y};
        }

        SDL_MouseMotionEvent MakeMotionEvent(Vec2 at, uint32_t which) {
            SDL_MouseMotionEvent motion{};
            motion.type = SDL_EVENT_MOUSE_MOTION;
            motion.which = which;
            motion.x = at.x;
            motion.y = at.y;
            return motion;
        }

        /// Presses at @p from, moves to @p to with the button held and releases there, as a person drags. @return whether a handler took the press
        bool DragOutputPoints(UIInput& input, Vec2 from, Vec2 to, const PressRequest& press) {
            static_cast<void>(input.DispatchMouseMotion(MakeMotionEvent(from, press.which)));
            const bool consumed = input.DispatchMouseButtonDown(MakeButtonEvent(from.x, from.y, press.button, press.which, true));
            Vec2 previous = from;
            for (int32_t move = 1; move <= kDragMoves; ++move) {
                const float t = static_cast<float>(move) / static_cast<float>(kDragMoves);
                // The last move is the end itself, not a sum that rounds beside it
                const Vec2 at = move == kDragMoves ? to : Vec2{from.x + (to.x - from.x) * t, from.y + (to.y - from.y) * t};
                SDL_MouseMotionEvent motion = MakeMotionEvent(at, press.which);
                // A handler follows a drag only while the button is in the state, and app code reads the relative motion
                motion.state = SDL_BUTTON_MASK(press.button);
                motion.xrel = at.x - previous.x;
                motion.yrel = at.y - previous.y;
                static_cast<void>(input.DispatchMouseMotion(motion));
                previous = at;
            }
            static_cast<void>(input.DispatchMouseButtonUp(MakeButtonEvent(to.x, to.y, press.button, press.which, false)));
            return consumed;
        }

        void HandleClickAt(ControlCall& call) {
            const JsonView params = call.Params();
            const auto x = ReadCoordinate(params, "x");
            const auto y = ReadCoordinate(params, "y");
            if (!x || !y) {
                call.Fail(ControlErrors::kInvalidParams, "'x' and 'y' have to be finite numbers");
                return;
            }
            const auto press = ReadPressRequest(call);
            if (!press) {
                return;
            }
            const auto output = ToOutputPoint(call, {*x, *y}, press->sceneSpace);
            if (!output) {
                return;
            }

            const PointClick click = ClickOutputPoint(CoreManager::GetUIInput(), output->x, output->y, press->button, press->which);

            InputClickAnswer answer;
            answer.consumed = click.consumed;
            answer.outputX = static_cast<double>(output->x);
            answer.outputY = static_cast<double>(output->y);
            answer.x = static_cast<double>(*x);
            answer.y = static_cast<double>(*y);
            call.ReplyObject(answer);
        }

        void HandleDragAt(ControlCall& call) {
            const JsonView params = call.Params();
            const auto x = ReadCoordinate(params, "x");
            const auto y = ReadCoordinate(params, "y");
            const auto toX = ReadCoordinate(params, "toX");
            const auto toY = ReadCoordinate(params, "toY");
            if (!x || !y || !toX || !toY) {
                call.Fail(ControlErrors::kInvalidParams, "'x', 'y', 'toX' and 'toY' have to be finite numbers");
                return;
            }
            const auto press = ReadPressRequest(call);
            if (!press) {
                return;
            }
            const auto from = ToOutputPoint(call, {*x, *y}, press->sceneSpace);
            if (!from) {
                return;
            }
            const auto to = ToOutputPoint(call, {*toX, *toY}, press->sceneSpace);
            if (!to) {
                return;
            }

            InputDragAnswer answer;
            answer.consumed = DragOutputPoints(CoreManager::GetUIInput(), *from, *to, *press);
            answer.outputToX = static_cast<double>(to->x);
            answer.outputToY = static_cast<double>(to->y);
            answer.outputX = static_cast<double>(from->x);
            answer.outputY = static_cast<double>(from->y);
            answer.toX = static_cast<double>(*toX);
            answer.toY = static_cast<double>(*toY);
            answer.x = static_cast<double>(*x);
            answer.y = static_cast<double>(*y);
            call.ReplyObject(answer);
        }

    }  // namespace

    bool FailClickWhileEditing(ControlCall& call) {
        if (!CoreManager::GetPlaySession().IsEditing()) {
            return false;
        }
        call.Fail(ControlErrors::kNoActiveApp, "no app runs while the scenes are edited, and a click would change the scene: call 'play' first");
        return true;
    }

    std::expected<uint8_t, ControlError> RequireParamButton(JsonView params) {
        if (!FindParam(params, "button")) {
            return static_cast<uint8_t>(SDL_BUTTON_LEFT);
        }
        if (const auto text = GetParamString(params, "button")) {
            if (*text == "left") {
                return static_cast<uint8_t>(SDL_BUTTON_LEFT);
            }
            if (*text == "right") {
                return static_cast<uint8_t>(SDL_BUTTON_RIGHT);
            }
            if (*text == "middle") {
                return static_cast<uint8_t>(SDL_BUTTON_MIDDLE);
            }
        }
        return std::unexpected(MakeControlError(ControlErrors::kInvalidParams, "'button' has to be \"left\", \"right\" or \"middle\""));
    }

    std::expected<uint32_t, ControlError> RequireParamPointer(JsonView params) {
        if (!FindParam(params, "which")) {
            return kControlPointerId;
        }
        const auto value = GetParamInt(params, "which");
        if (!value || *value < 0 || *value > static_cast<int64_t>(std::numeric_limits<uint32_t>::max())) {
            return std::unexpected(MakeControlError(ControlErrors::kInvalidParams, "'which' has to be a pointer id, an integer from 0 to 4294967295"));
        }
        return static_cast<uint32_t>(*value);
    }

    PointClick ClickOutputPoint(UIInput& input, float x, float y, uint8_t button, uint32_t which) {
        static_cast<void>(input.DispatchMouseMotion(MakeMotionEvent({x, y}, which)));
        PointClick click;
        click.consumed = input.DispatchMouseButtonDown(MakeButtonEvent(x, y, button, which, true));
        click.taker = input.LastPressTaker();
        static_cast<void>(input.DispatchMouseButtonUp(MakeButtonEvent(x, y, button, which, false)));
        return click;
    }

    bool WheelOutputPoint(UIInput& input, float x, float y, float dx, float dy, bool flipped, uint32_t which) {
        SDL_MouseWheelEvent event{};
        event.type = SDL_EVENT_MOUSE_WHEEL;
        event.which = which;
        event.x = dx;
        event.y = dy;
        event.direction = flipped ? SDL_MOUSEWHEEL_FLIPPED : SDL_MOUSEWHEEL_NORMAL;
        event.mouse_x = x;
        event.mouse_y = y;
        return input.DispatchMouseWheel(event);
    }

    void RegisterInputControl(ControlService& service) {
        service.RegisterHandler("click_at", HandleClickAt);
        service.DescribeMethod("click_at", {"Clicks at a point as a person does, with no element name: a scene target or a canvas under the point takes it",
                                            {{"x", "number", true, "The horizontal position"},
                                             {"y", "number", true, "The vertical position"},
                                             {"space", "string", false, "\"output\" (default): render output pixels; \"scene\": scene units of the active scene"},
                                             {"button", "string", false, "\"left\" (default), \"right\" or \"middle\""},
                                             {"which", "number", false, "The pointer id, default 0"}},
                                            /*quiet=*/false,
                                            /*movesApp=*/true});
        service.RegisterHandler("drag_at", HandleDragAt);
        service.DescribeMethod("drag_at", {"Presses at a point, moves with the button held and releases at another, as a person drags a slider or a piece",
                                           {{"x", "number", true, "Where the press is, horizontal"},
                                            {"y", "number", true, "Where the press is, vertical"},
                                            {"toX", "number", true, "Where the release is, horizontal"},
                                            {"toY", "number", true, "Where the release is, vertical"},
                                            {"space", "string", false, "\"output\" (default): render output pixels; \"scene\": scene units of the active scene"},
                                            {"button", "string", false, "\"left\" (default), \"right\" or \"middle\""},
                                            {"which", "number", false, "The pointer id, default 0"}},
                                           /*quiet=*/false,
                                           /*movesApp=*/true});
        service.RegisterHandler("wheel_at", HandleWheelAt);
        service.DescribeMethod("wheel_at", {"Turns the mouse wheel at a point in output pixels: a scrollable document or a canvas under the point may take it",
                                            {{"x", "number", true, "The horizontal position, output pixels"},
                                             {"y", "number", true, "The vertical position, output pixels"},
                                             {"dx", "number", false, "The horizontal amount as SDL gives it, positive to the right; dx or dy is needed"},
                                             {"dy", "number", false, "The vertical amount as SDL gives it, positive away from the user (up); dx or dy is needed"},
                                             {"flipped", "boolean", false, "true: the event says SDL_MOUSEWHEEL_FLIPPED (the values are opposite)"},
                                             {"which", "number", false, "The pointer id, default 0"}},
                                            /*quiet=*/false,
                                            /*movesApp=*/true});
    }

}  // namespace BECore
