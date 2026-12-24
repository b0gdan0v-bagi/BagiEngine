#include "InputMapControl.h"

#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/ActionsLibrary.h>
#include <BECore/Input/InputAnswers.h>
#include <BECore/Input/InputMap.h>
#include <BECore/Time/FrameDemand.h>
#include <Events/InputEvents.h>
#include <SDL3/SDL_keyboard.h>
#include <chrono>
#include <cmath>

namespace BECore {

    namespace {

        constexpr StringView kStatePress = "press";
        constexpr StringView kStateDown = "down";
        constexpr StringView kStateUp = "up";

        /// Input of a client starts the idle time of the decorative loops again, as the person's does
        void NoteControlInput() {
            CoreManager::GetFrameDemand().NoteInput(std::chrono::steady_clock::now());
        }

        /// The rows @p isDriven names and those that hold something now
        void ReplyState(ControlCall& call, const InputMap& map, FunctionRef<bool(PoolString)> isDriven) {
            InputStateAnswer answer;
            answer.actions.reserve(map.GetActions().size());
            for (const PoolString name : map.GetActions()) {
                const bool down = map.IsDown(name);
                if (down || isDriven(name)) {
                    InputStateActionAnswer& action = answer.actions.emplace_back();
                    action.down = down;
                    action.name = name;
                }
            }
            answer.axes.reserve(map.GetAxes().size());
            for (const PoolString name : map.GetAxes()) {
                const float value = map.GetAxis(name);
                if (value != 0.0f || isDriven(name)) {
                    InputStateAxisAnswer& axis = answer.axes.emplace_back();
                    axis.name = name;
                    axis.value = static_cast<double>(value);
                }
            }
            call.ReplyObject(answer);
        }

        void HandleKey(ControlCall& call, InputMap& map, bool down) {
            const auto name = RequireParamString(call.Params(), "key");
            if (!name) {
                call.Fail(name.error());
                return;
            }
            const auto scancode = FindControlKey(*name);
            if (!scancode) {
                call.Fail(scancode.error());
                return;
            }
            if (down && FailPressWhileEditing(call)) {
                return;
            }

            SetControlKey(map, *scancode, down);
            ReplyState(call, map, [&map, code = *scancode](PoolString row) { return map.IsBoundToKey(row, code); });
        }

        void HandleAxis(ControlCall& call, InputMap& map, const ControlNamedInput& input) {
            const JsonView params = call.Params();
            const auto value = GetParamNumber(params, "value");
            if (FindParam(params, "state") || !value || !(std::fabs(*value) <= 1.0)) {
                call.Fail(ControlErrors::kInvalidParams, Format("'{}' is an axis: it takes 'value', a number from -1 to 1 (0 releases), and no 'state'", input.name.ToStringView()));
                return;
            }
            if (*value != 0.0 && FailPressWhileEditing(call)) {
                return;
            }

            HoldControlInput(map, input, static_cast<float>(*value));
            ReplyState(call, map, [&input](PoolString row) { return row == input.name; });
        }

        void HandleAction(ControlCall& call, InputMap& map, const ControlNamedInput& input) {
            const JsonView params = call.Params();
            if (FindParam(params, "value")) {
                call.Fail(ControlErrors::kInvalidParams, Format("'{}' is an action: it takes 'state' and no 'value'", input.name.ToStringView()));
                return;
            }
            String state(kStatePress);
            if (FindParam(params, "state")) {
                const auto given = GetParamString(params, "state");
                if (!given || (*given != kStatePress && *given != kStateDown && *given != kStateUp)) {
                    call.Fail(ControlErrors::kInvalidParams, "'state' has to be \"press\", \"down\" or \"up\"");
                    return;
                }
                state = *given;
            }
            if (input.kind == ControlNameKind::Unbound && state != kStatePress) {
                call.Fail(ControlErrors::kInvalidParams, Format("'{}' has no binding in InputActions, so it can only be pressed", input.name.ToStringView()));
                return;
            }
            if (state != kStateUp && FailPressWhileEditing(call)) {
                return;
            }

            if (state == kStatePress) {
                PressControlAction(map, input);
            } else {
                HoldControlInput(map, input, state == kStateDown ? 1.0f : 0.0f);
            }
            ReplyState(call, map, [&input](PoolString row) { return row == input.name; });
        }

        void HandleInputAction(ControlCall& call, InputMap& map) {
            const auto text = RequireParamString(call.Params(), "name");
            if (!text) {
                call.Fail(text.error());
                return;
            }
            const auto input = FindControlInput(map, *text);
            if (!input) {
                call.Fail(input.error());
            } else if (input->kind == ControlNameKind::Axis) {
                HandleAxis(call, map, *input);
            } else {
                HandleAction(call, map, *input);
            }
        }

    }  // namespace

    std::expected<SDL_Scancode, ControlError> FindControlKey(StringView text) {
        const String name(text);
        const SDL_Scancode scancode = SDL_GetScancodeFromName(name.c_str());
        if (scancode == SDL_SCANCODE_UNKNOWN) {
            return std::unexpected(
                MakeControlError(ControlErrors::kInvalidParams, Format("'key' '{}' names no key: give an SDL scancode name, e.g. \"Space\", \"Left\" or \"A\"", ShownClientText(name))));
        }
        return scancode;
    }

    std::expected<ControlNamedInput, ControlError> FindControlInput(const InputMap& map, StringView text) {
        const Optional<PoolString> name = PoolString::Find(text);
        if (name && map.HasAxis(*name)) {
            return ControlNamedInput{*name, ControlNameKind::Axis};
        }
        if (name && map.HasAction(*name)) {
            return ControlNamedInput{*name, ControlNameKind::Action};
        }
        if (name && CoreManager::GetActionsLibrary().Contains(*name)) {
            return ControlNamedInput{*name, ControlNameKind::Unbound};
        }
        return std::unexpected(MakeControlError(ControlErrors::kInvalidParams, Format("there is no action or axis '{}': 'input_state' lists the mapped ones", ShownClientText(String(text)))));
    }

    bool FailPressWhileEditing(ControlCall& call) {
        // A press would reach handlers that change authored content, as a click does
        if (!CoreManager::GetPlaySession().IsEditing()) {
            return false;
        }
        call.Fail(ControlErrors::kNoActiveApp, "no app runs while the scenes are edited, so nothing may be pressed: call 'play' first");
        return true;
    }

    void SetControlKey(InputMap& map, SDL_Scancode scancode, bool down) {
        NoteControlInput();
        const SDL_Keycode key = SDL_GetKeyFromScancode(scancode, SDL_KMOD_NONE, true);
        if (down) {
            map.DispatchKeyDown(scancode, key, SDL_KMOD_NONE, false, InputSource::Control);
        } else {
            map.DispatchKeyUp(scancode, key, SDL_KMOD_NONE, InputSource::Control);
        }
    }

    void HoldControlInput(InputMap& map, const ControlNamedInput& input, float value) {
        NoteControlInput();
        switch (input.kind) {
            case ControlNameKind::Axis:
                map.SetInjectedAxis(input.name, value);
                break;
            case ControlNameKind::Action:
                map.SetInjectedAction(input.name, value != 0.0f);
                break;
            case ControlNameKind::Unbound:
                if (value != 0.0f) {
                    InputEvents::ActionEvent::Emit(input.name);
                }
                break;
        }
    }

    void PressControlAction(InputMap& map, const ControlNamedInput& input) {
        NoteControlInput();
        if (input.kind == ControlNameKind::Unbound) {
            InputEvents::ActionEvent::Emit(input.name);
        } else {
            map.PressAction(input.name);
        }
    }

    void RegisterInputMapControl(ControlService& service, InputMap& map) {
        service.RegisterHandler("key_down", [&map](ControlCall& call) { HandleKey(call, map, true); });
        service.DescribeMethod("key_down", {"Holds a key as the keyboard does: its bindings act and the app hears the key; no text is typed",
                                            {{"key", "string", true, "An SDL scancode name, as InputActions.xml takes: \"Space\", \"Left\", \"A\""}},
                                            /*quiet=*/false,
                                            /*movesApp=*/true});
        service.RegisterHandler("key_up", [&map](ControlCall& call) { HandleKey(call, map, false); });
        service.DescribeMethod("key_up", {"Releases a key that key_down holds", {{"key", "string", true, "The name given to key_down"}}, /*quiet=*/false, /*movesApp=*/true});
        service.RegisterHandler("input_action", [&map](ControlCall& call) { HandleInputAction(call, map); });
        service.DescribeMethod("input_action", {"Presses or holds an action, or sets an axis, by its name, with no key",
                                                {{"name", "string", true, "An action or axis of InputActions, or an action a button sends"},
                                                 {"state", "string", false, "For an action: \"press\" (default), \"down\" or \"up\""},
                                                 {"value", "number", false, "For an axis: from -1 to 1, 0 releases"}},
                                                /*quiet=*/false,
                                                /*movesApp=*/true});
        service.RegisterHandler("input_state", [&map](ControlCall& call) { ReplyState(call, map, [](PoolString) { return true; }); });
        service.DescribeMethod("input_state", {"The mapped actions and axes with what is held now", {}, true});
    }

}  // namespace BECore
