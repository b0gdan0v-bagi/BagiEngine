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

        /// A press while the scenes are edited would reach handlers that change authored content, as a click does; a release is always taken
        [[nodiscard]] bool FailPressWhileEditing(ControlCall& call) {
            if (!CoreManager::GetPlaySession().IsEditing()) {
                return false;
            }
            call.Fail(ControlErrors::kNoActiveApp, "no app runs while the scenes are edited, so nothing may be pressed: call 'play' first");
            return true;
        }

        /// Input of a client starts the idle time of the decorative loops again, as the person's does
        void NoteControlInput() {
            CoreManager::GetFrameDemand().NoteInput(std::chrono::steady_clock::now());
        }

        void ReplyState(ControlCall& call, const InputMap& map) {
            InputStateAnswer answer;
            answer.actions.reserve(map.GetActions().size());
            for (const PoolString name : map.GetActions()) {
                InputStateActionAnswer& action = answer.actions.emplace_back();
                action.down = map.IsDown(name);
                action.name = name;
            }
            answer.axes.reserve(map.GetAxes().size());
            for (const PoolString name : map.GetAxes()) {
                InputStateAxisAnswer& axis = answer.axes.emplace_back();
                axis.name = name;
                axis.value = static_cast<double>(map.GetAxis(name));
            }
            call.ReplyObject(answer);
        }

        void HandleKey(ControlCall& call, InputMap& map, bool down) {
            const auto name = RequireParamString(call.Params(), "key");
            if (!name) {
                call.Fail(name.error());
                return;
            }
            const SDL_Scancode scancode = SDL_GetScancodeFromName(name->c_str());
            if (scancode == SDL_SCANCODE_UNKNOWN) {
                call.Fail(ControlErrors::kInvalidParams, Format("'key' '{}' names no key: give an SDL scancode name, e.g. \"Space\", \"Left\" or \"A\"", ShownClientText(*name)));
                return;
            }
            if (down && FailPressWhileEditing(call)) {
                return;
            }

            NoteControlInput();
            const SDL_Keycode key = SDL_GetKeyFromScancode(scancode, SDL_KMOD_NONE, true);
            if (down) {
                map.DispatchKeyDown(scancode, key, SDL_KMOD_NONE, false, InputSource::Control);
            } else {
                map.DispatchKeyUp(scancode, key, SDL_KMOD_NONE, InputSource::Control);
            }
            ReplyState(call, map);
        }

        void HandleAxis(ControlCall& call, InputMap& map, PoolString name) {
            const JsonView params = call.Params();
            const auto value = GetParamNumber(params, "value");
            if (FindParam(params, "state") || !value || !(std::fabs(*value) <= 1.0)) {
                call.Fail(ControlErrors::kInvalidParams, Format("'{}' is an axis: it takes 'value', a number from -1 to 1 (0 releases), and no 'state'", name.ToStringView()));
                return;
            }
            if (*value != 0.0 && FailPressWhileEditing(call)) {
                return;
            }

            NoteControlInput();
            map.SetInjectedAxis(name, static_cast<float>(*value));
            ReplyState(call, map);
        }

        void HandleAction(ControlCall& call, InputMap& map, PoolString name) {
            const JsonView params = call.Params();
            if (FindParam(params, "value")) {
                call.Fail(ControlErrors::kInvalidParams, Format("'{}' is an action: it takes 'state' and no 'value'", name.ToStringView()));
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
            const bool mapped = map.HasAction(name);
            if (!mapped && state != kStatePress) {
                call.Fail(ControlErrors::kInvalidParams, Format("'{}' has no binding in InputActions, so it can only be pressed", name.ToStringView()));
                return;
            }
            if (state != kStateUp && FailPressWhileEditing(call)) {
                return;
            }

            NoteControlInput();
            if (state != kStatePress) {
                map.SetInjectedAction(name, state == kStateDown);
            } else if (mapped) {
                map.PressAction(name);
            } else {
                InputEvents::ActionEvent::Emit(name);
            }
            ReplyState(call, map);
        }

        void HandleInputAction(ControlCall& call, InputMap& map) {
            const auto text = RequireParamString(call.Params(), "name");
            if (!text) {
                call.Fail(text.error());
                return;
            }
            const Optional<PoolString> name = PoolString::Find(StringView(text->c_str(), text->size()));
            if (name && map.HasAxis(*name)) {
                HandleAxis(call, map, *name);
            } else if (name && (map.HasAction(*name) || CoreManager::GetActionsLibrary().Contains(*name))) {
                HandleAction(call, map, *name);
            } else {
                call.Fail(ControlErrors::kInvalidParams, Format("there is no action or axis '{}': 'input_state' lists the mapped ones", ShownClientText(*text)));
            }
        }

    }  // namespace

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
        service.RegisterHandler("input_state", [&map](ControlCall& call) { ReplyState(call, map); });
        service.DescribeMethod("input_state", {"The mapped actions and axes with what is held now", {}, true});
    }

}  // namespace BECore
