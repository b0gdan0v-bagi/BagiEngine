#include "InputMap.h"

#include <BECore/Config/ConfigManager.h>
#include <BECore/Config/ConfigNames.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/ActionsLibrary.h>
#include <BECore/Input/InputActions.h>
#include <BECore/Input/InputObserver.h>
#include <BECore/Input/UIInput.h>
#include <BECore/Reflection/OpenDeserializer.h>
#include <Events/ConfigEvents.h>
#include <Events/InputEvents.h>
#include <Events/SDLEvents.h>
#include <Generated/InputActions.gen.hpp>
#include <SDL3/SDL_keyboard.h>
#include <SDL3/SDL_mouse.h>
#include <cmath>

namespace BECore {

    namespace {

        constexpr StringView kLeftMouse = "left";
        constexpr StringView kRightMouse = "right";
        constexpr StringView kMiddleMouse = "middle";

        constexpr StringView kMovementX = "x";
        constexpr StringView kMovementY = "y";

        constexpr uint16_t kMouseBit = 1;
        constexpr uint32_t kTouchMousePlace = 1 + kMaxFingerPointers;

        /// The bit of a pointer among the holders of a mouse button: the mouse and a pen are one holder; the mouse SDL synthesizes from a touch and each finger are
        /// their own, so their release never drops a held mouse button
        uint16_t HolderBit(uint32_t which) {
            if (IsFingerPointer(which)) {
                return static_cast<uint16_t>(kMouseBit << (1 + which - kFingerPointerBase));
            }
            return which == SDL_TOUCH_MOUSEID ? static_cast<uint16_t>(kMouseBit << kTouchMousePlace) : kMouseBit;
        }

        float Clamped(float value) {
            return std::isnan(value) ? 0.0f : std::clamp(value, -1.0f, 1.0f);
        }

        float OutsideDeadzone(float value, float deadzone) {
            const float past = std::abs(value) - deadzone;
            return past > 0.0f ? std::copysign(past / (1.0f - deadzone), value) : 0.0f;
        }

        // Squares and not std::abs: Apple clang 17 at -O2 drops the abs of the running value in the loop over the pads, so a resting pad wins
        void TakeLarger(float& value, float candidate) {
            if (candidate * candidate > value * value) {
                value = candidate;
            }
        }

        Optional<int> ScancodeOf(const String& name) {
            const SDL_Scancode code = SDL_GetScancodeFromName(name.c_str());
            return code != SDL_SCANCODE_UNKNOWN ? Optional<int>(code) : std::nullopt;
        }

        Optional<int> MouseButtonOf(const String& name) {
            const StringView text(name.data(), name.size());
            if (text == kLeftMouse) {
                return SDL_BUTTON_LEFT;
            }
            if (text == kRightMouse) {
                return SDL_BUTTON_RIGHT;
            }
            if (text == kMiddleMouse) {
                return SDL_BUTTON_MIDDLE;
            }
            return std::nullopt;
        }

        Optional<int> MovementSideOf(const String& name) {
            const StringView text(name.data(), name.size());
            if (text == kMovementX) {
                return 0;
            }
            if (text == kMovementY) {
                return 1;
            }
            return std::nullopt;
        }

        Optional<int> GamepadButtonOf(const String& name) {
            const SDL_GamepadButton button = SDL_GetGamepadButtonFromString(name.c_str());
            return button != SDL_GAMEPAD_BUTTON_INVALID ? Optional<int>(button) : std::nullopt;
        }

        Optional<int> GamepadAxisOf(const String& name) {
            const SDL_GamepadAxis axis = SDL_GetGamepadAxisFromString(name.c_str());
            return axis != SDL_GAMEPAD_AXIS_INVALID ? Optional<int>(axis) : std::nullopt;
        }

        Optional<size_t> PlaceOf(const Vector<PoolString>& names, PoolString name) {
            const auto it = eastl::find(names.begin(), names.end(), name);
            return it != names.end() ? Optional<size_t>(static_cast<size_t>(it - names.begin())) : std::nullopt;
        }

    }  // namespace

    InputMap::InputMap() {
        Subscribe<ConfigEvents::ConfigChangedEvent, &InputMap::OnConfigChanged>(this);
    }

    void InputMap::Reload() {
        InputActions bindings;
        if (auto deserializer = CoreManager::GetConfigManager().CreateDeserializer(ConfigNames::inputActions.View())) {
            bindings.Deserialize(*deserializer);
            deserializer->FinishLoad();
            LogDeserializeErrors(ConfigNames::inputActions.View(), *deserializer);
        }
        SetBindings(bindings);
    }

    void InputMap::OnConfigChanged(const ConfigEvents::ConfigChangedEvent& event) {
        if (event.name == ConfigNames::inputActions) {
            Reload();
        }
    }

    void InputMap::SetBindings(const InputActions& bindings) {
        _bindings.clear();
        _actionNames.clear();
        _axisNames.clear();
        _actions.clear();
        _axes.clear();
        AddActionRows(bindings);
        AddAxisRows(bindings);
        ReleaseAll();
        for (const PoolString name : _actionNames) {
            CoreManager::GetActionsLibrary().Add(name);
        }
    }

    void InputMap::AddActionRows(const InputActions& bindings) {
        for (size_t i = 0; i < bindings._actions.size(); ++i) {
            const InputActionRow& row = bindings._actions[i];
            const int sources = !row._key.empty() + !row._mouse.empty() + !row._button.empty() + !row._gamepadAxis.empty();
            if (row._action.Empty() || sources != 1) {
                LOG_ERROR("InputActions: actions[{}] '{}' needs an action and exactly one of key, mouse, button and gamepadAxis", i, row._action.ToStringView());
                continue;
            }

            Binding binding;
            Optional<int> code;
            if (!row._key.empty()) {
                binding.kind = InputBindingKind::Key;
                code = ScancodeOf(row._key);
            } else if (!row._mouse.empty()) {
                binding.kind = InputBindingKind::Mouse;
                code = MouseButtonOf(row._mouse);
            } else if (!row._button.empty()) {
                binding.kind = InputBindingKind::Button;
                code = GamepadButtonOf(row._button);
            } else {
                binding.kind = InputBindingKind::Axis;
                binding.limit = row._threshold;
                code = GamepadAxisOf(row._gamepadAxis);
                if (!(std::abs(row._threshold) > 0.0f && std::abs(row._threshold) <= 1.0f)) {
                    LOG_ERROR("InputActions: actions[{}] '{}' has a threshold of {}, it is in [-1, 1] and not 0", i, row._action.ToStringView(), row._threshold);
                    continue;
                }
            }
            if (!code) {
                LOG_ERROR("InputActions: actions[{}] '{}' names no key, mouse button, gamepad button or gamepad axis that exists", i, row._action.ToStringView());
                continue;
            }
            binding.code = *code;

            Optional<size_t> target = PlaceOf(_actionNames, row._action);
            if (!target) {
                if (_actionNames.size() == kMaxNames) {
                    LOG_ERROR("InputActions: actions[{}] '{}' is one action too many, at most {}", i, row._action.ToStringView(), kMaxNames);
                    continue;
                }
                target = _actionNames.size();
                _actionNames.push_back(row._action);
                _actions.push_back({});
            }
            binding.target = static_cast<uint16_t>(*target);
            _bindings.push_back(binding);
        }
    }

    void InputMap::AddAxisRows(const InputActions& bindings) {
        for (size_t i = 0; i < bindings._axes.size(); ++i) {
            const InputAxisRow& row = bindings._axes[i];
            const bool keys = !row._negativeKey.empty() || !row._positiveKey.empty();
            const bool buttons = !row._negativeButton.empty() || !row._positiveButton.empty();
            const bool stick = !row._gamepadAxis.empty();
            const bool mouse = !row._mouse.empty();
            if (row._axis.Empty() || keys + buttons + stick + mouse != 1) {
                LOG_ERROR("InputActions: axes[{}] '{}' needs an axis and exactly one of a key pair, a button pair, gamepadAxis and mouse", i, row._axis.ToStringView());
                continue;
            }
            if (PlaceOf(_actionNames, row._axis)) {
                LOG_ERROR("InputActions: axes[{}] '{}' is already an action", i, row._axis.ToStringView());
                continue;
            }

            Binding binding;
            binding.toAxis = true;
            Optional<int> positive;
            Optional<int> negative = kNoCode;
            if (mouse) {
                binding.kind = InputBindingKind::MouseMovement;
                binding.limit = row._sensitivity;
                positive = MovementSideOf(row._mouse);
                if (!std::isfinite(row._sensitivity) || row._sensitivity == 0.0f) {
                    LOG_ERROR("InputActions: axes[{}] '{}' has a sensitivity of {}, it is a finite number and not 0", i, row._axis.ToStringView(), row._sensitivity);
                    continue;
                }
            } else if (stick) {
                binding.kind = InputBindingKind::Axis;
                binding.limit = row._deadzone;
                positive = GamepadAxisOf(row._gamepadAxis);
                if (!(row._deadzone >= 0.0f && row._deadzone < 1.0f)) {
                    LOG_ERROR("InputActions: axes[{}] '{}' has a deadzone of {}, it is in [0, 1)", i, row._axis.ToStringView(), row._deadzone);
                    continue;
                }
            } else {
                binding.kind = keys ? InputBindingKind::Key : InputBindingKind::Button;
                const auto resolve = keys ? &ScancodeOf : &GamepadButtonOf;
                const String& positiveName = keys ? row._positiveKey : row._positiveButton;
                const String& negativeName = keys ? row._negativeKey : row._negativeButton;
                positive = positiveName.empty() ? Optional<int>(kNoCode) : resolve(positiveName);
                if (!negativeName.empty()) {
                    negative = resolve(negativeName);
                }
            }
            if (!positive || !negative) {
                LOG_ERROR("InputActions: axes[{}] '{}' names no key, gamepad button, gamepad axis or mouse side that exists", i, row._axis.ToStringView());
                continue;
            }
            binding.code = *positive;
            binding.negative = *negative;

            Optional<size_t> target = PlaceOf(_axisNames, row._axis);
            if (target && _axes[*target].fromMouse != mouse) {
                LOG_ERROR("InputActions: axes[{}] '{}' mixes mouse rows with others, an axis takes one or the other", i, row._axis.ToStringView());
                continue;
            }
            if (!target) {
                if (_axisNames.size() == kMaxNames) {
                    LOG_ERROR("InputActions: axes[{}] '{}' is one axis too many, at most {}", i, row._axis.ToStringView(), kMaxNames);
                    continue;
                }
                target = _axisNames.size();
                _axisNames.push_back(row._axis);
                _axes.push_back({.fromMouse = mouse});
            }
            binding.target = static_cast<uint16_t>(*target);
            _bindings.push_back(binding);
        }
    }

    void InputMap::DispatchKeyDown(SDL_Scancode scancode, SDL_Keycode key, SDL_Keymod mod, bool repeat, InputSource source) {
        if (CoreManager::GetUIInput().GetTextInput().DispatchKeyDown(key, mod, repeat)) {
            return;
        }
        if (_observer != nullptr && source == InputSource::Device) {
            _observer->OnKeyDown(scancode, repeat);
        }
        // Escape is the desktop's Back for what the UI shows: it never reaches the app's Back handlers, which may quit
        if (key == SDLK_ESCAPE && !repeat && CoreManager::GetUIInput().DispatchBack()) {
            return;
        }
        // Not for a repeat: after a ReleaseAll() the key still down would press its actions again
        if (!repeat) {
            SetKey(scancode, true, source);
        }
        SDLEvents::KeyDownEvent::Emit(key, mod, repeat);
    }

    void InputMap::DispatchKeyUp(SDL_Scancode scancode, SDL_Keycode key, SDL_Keymod mod, InputSource source) {
        if (_observer != nullptr && source == InputSource::Device) {
            _observer->OnKeyUp(scancode);
        }
        SetKey(scancode, false, source);
        SDLEvents::KeyUpEvent::Emit(key, mod);
    }

    void InputMap::SetKey(SDL_Scancode scancode, bool down, InputSource source) {
        if (scancode <= SDL_SCANCODE_UNKNOWN || scancode >= SDL_SCANCODE_COUNT) {
            return;
        }
        const uint8_t bit = static_cast<uint8_t>(1u << static_cast<uint8_t>(source));
        _keys[scancode] = static_cast<uint8_t>(down ? _keys[scancode] | bit : _keys[scancode] & ~bit);
        Commit();
    }

    void InputMap::SetMouseButton(uint8_t button, uint32_t which, bool down) {
        if (button < SDL_BUTTON_LEFT || button > SDL_BUTTON_RIGHT) {
            return;
        }
        uint16_t& holders = _mouse[button - SDL_BUTTON_LEFT];
        holders = static_cast<uint16_t>(down ? holders | HolderBit(which) : holders & ~HolderBit(which));
        // Every lifted or cancelled finger gets here, so a control that lost track of it leaves nothing held
        if (button == SDL_BUTTON_LEFT && !down) {
            ErasePointerHolds(which);
        }
        Commit();
    }

    void InputMap::SetGamepadButton(SDL_JoystickID pad, SDL_GamepadButton button, bool down) {
        if (button < 0 || button >= SDL_GAMEPAD_BUTTON_COUNT) {
            return;
        }
        Gamepad* const gamepad = down ? TakeGamepad(pad) : FindGamepad(pad);
        if (gamepad == nullptr) {
            return;
        }
        const uint32_t bit = 1u << static_cast<uint32_t>(button);
        gamepad->buttons = down ? gamepad->buttons | bit : gamepad->buttons & ~bit;
        Commit();
    }

    void InputMap::SetGamepadAxis(SDL_JoystickID pad, SDL_GamepadAxis axis, float value) {
        if (axis < 0 || axis >= SDL_GAMEPAD_AXIS_COUNT) {
            return;
        }
        const float clamped = Clamped(value);
        Gamepad* const gamepad = clamped != 0.0f ? TakeGamepad(pad) : FindGamepad(pad);
        if (gamepad == nullptr) {
            return;
        }
        gamepad->axes[axis] = clamped;
        Commit();
    }

    void InputMap::RemoveGamepad(SDL_JoystickID pad) {
        if (Gamepad* const gamepad = FindGamepad(pad)) {
            *gamepad = {};
            Commit();
        }
    }

    void InputMap::SetInjectedAction(PoolString action, bool down) {
        if (const Optional<size_t> place = PlaceOf(_actionNames, action)) {
            _actions[*place].injected = down;
            Commit();
        }
    }

    bool InputMap::PressAction(PoolString action) {
        const Optional<size_t> place = PlaceOf(_actionNames, action);
        if (!place) {
            return false;
        }
        if (!_actions[*place].down) {
            InputEvents::ActionEvent::Emit(action);
        }
        return true;
    }

    void InputMap::SetInjectedAxis(PoolString axis, float value) {
        if (const Optional<size_t> place = PlaceOf(_axisNames, axis); place && !_axes[*place].fromMouse) {
            _axes[*place].injected = Clamped(value);
            Commit();
        }
    }

    void InputMap::SetPointerAction(uint32_t which, PoolString action, bool down) {
        if (const Optional<size_t> place = PlaceOf(_actionNames, action)) {
            SetPointerHold(which, false, *place, down ? 1.0f : 0.0f);
        }
    }

    void InputMap::SetPointerAxis(uint32_t which, PoolString axis, float value) {
        if (const Optional<size_t> place = PlaceOf(_axisNames, axis); place && !_axes[*place].fromMouse) {
            SetPointerHold(which, true, *place, Clamped(value));
        }
    }

    void InputMap::SetPointerHold(uint32_t which, bool toAxis, size_t target, float value) {
        const auto hold = eastl::find_if(_pointerHolds.begin(), _pointerHolds.end(),
                                         [which, toAxis, target](const PointerHold& held) { return held.which == which && held.toAxis == toAxis && held.target == target; });
        const bool held = hold != _pointerHolds.end();
        if (value == 0.0f) {
            if (!held) {
                return;
            }
            _pointerHolds.erase(hold);
        } else if (held) {
            hold->value = value;
        } else if (_pointerHolds.size() < kMaxPointerHolds) {
            _pointerHolds.push_back({.which = which, .target = static_cast<uint16_t>(target), .toAxis = toAxis, .value = value});
        } else {
            return;
        }
        Commit();
    }

    bool InputMap::ErasePointerHolds(uint32_t which) {
        const auto kept = eastl::remove_if(_pointerHolds.begin(), _pointerHolds.end(), [which](const PointerHold& hold) { return hold.which == which; });
        const bool erased = kept != _pointerHolds.end();
        _pointerHolds.erase(kept, _pointerHolds.end());
        return erased;
    }

    void InputMap::ReleasePointer(uint32_t which) {
        if (ErasePointerHolds(which)) {
            Commit();
        }
    }

    void InputMap::ReleasePointers() {
        ++_pointerReleaseCount;
        if (!_pointerHolds.empty()) {
            _pointerHolds.clear();
            Commit();
        }
    }

    void InputMap::AddMouseMovement(float dx, float dy) {
        if (_observer != nullptr) {
            _observer->OnMouseMovement(dx, dy);
        }
        _pendingMovement[0] += dx;
        _pendingMovement[1] += dy;
    }

    void InputMap::LatchMouseMovement() {
        constexpr Array<float, kMovementSides> kStill{};
        if (_pendingMovement == kStill && _movement == kStill) {
            return;
        }
        _movement = std::exchange(_pendingMovement, kStill);
        Commit();
    }

    void InputMap::ReleaseAll() {
        _keys = {};
        _mouse = {};
        _gamepads = {};
        _pointerHolds.clear();
        ++_pointerReleaseCount;
        _pendingMovement = {};
        _movement = {};
        eastl::fill(_actions.begin(), _actions.end(), ActionState{});
        for (AxisState& axis : _axes) {
            axis = {.fromMouse = axis.fromMouse};
        }
    }

    bool InputMap::IsDown(PoolString action) const {
        const Optional<size_t> place = PlaceOf(_actionNames, action);
        return place && _actions[*place].down;
    }

    float InputMap::GetAxis(PoolString axis) const {
        const Optional<size_t> place = PlaceOf(_axisNames, axis);
        return place ? _axes[*place].value : 0.0f;
    }

    bool InputMap::HasAction(PoolString action) const {
        return PlaceOf(_actionNames, action).has_value();
    }

    bool InputMap::HasAxis(PoolString axis) const {
        return PlaceOf(_axisNames, axis).has_value();
    }

    bool InputMap::IsMouseAxis(PoolString axis) const {
        const Optional<size_t> place = PlaceOf(_axisNames, axis);
        return place && _axes[*place].fromMouse;
    }

    bool InputMap::IsBoundToKey(PoolString name, SDL_Scancode scancode) const {
        return eastl::any_of(_bindings.begin(), _bindings.end(), [this, name, code = static_cast<int>(scancode)](const Binding& binding) {
            const PoolString target = binding.toAxis ? _axisNames[binding.target] : _actionNames[binding.target];
            return binding.kind == InputBindingKind::Key && target == name && (binding.code == code || (binding.toAxis && binding.negative == code));
        });
    }

    bool InputMap::IsAnyHeld() const {
        return eastl::any_of(_actions.begin(), _actions.end(), [](const ActionState& action) { return action.down; }) ||
               eastl::any_of(_axes.begin(), _axes.end(), [](const AxisState& axis) { return axis.value != 0.0f; }) ||
               eastl::any_of(_pendingMovement.begin(), _pendingMovement.end(), [](float moved) { return moved != 0.0f; });
    }

    bool InputMap::IsCodeHeld(InputBindingKind kind, int code) const {
        if (code == kNoCode) {
            return false;
        }
        switch (kind) {
            case InputBindingKind::Key:
                return _keys[code] != 0;
            case InputBindingKind::Mouse:
                return _mouse[code - SDL_BUTTON_LEFT] != 0;
            case InputBindingKind::Button:
                return eastl::any_of(_gamepads.begin(), _gamepads.end(), [code](const Gamepad& pad) { return (pad.buttons & (1u << static_cast<uint32_t>(code))) != 0; });
            case InputBindingKind::Axis:
            case InputBindingKind::MouseMovement:
                break;
        }
        return false;
    }

    bool InputMap::IsBindingDown(const Binding& binding) const {
        if (binding.kind != InputBindingKind::Axis) {
            return IsCodeHeld(binding.kind, binding.code);
        }
        return eastl::any_of(_gamepads.begin(), _gamepads.end(), [&binding](const Gamepad& pad) {
            const float value = pad.axes[binding.code];
            return binding.limit > 0.0f ? value >= binding.limit : value <= binding.limit;
        });
    }

    float InputMap::ValueOf(const Binding& binding) const {
        if (binding.kind == InputBindingKind::MouseMovement) {
            return _movement[binding.code] * binding.limit;
        }
        if (binding.kind != InputBindingKind::Axis) {
            return static_cast<float>(IsCodeHeld(binding.kind, binding.code)) - static_cast<float>(IsCodeHeld(binding.kind, binding.negative));
        }
        float value = 0.0f;
        for (const Gamepad& pad : _gamepads) {
            TakeLarger(value, OutsideDeadzone(pad.axes[binding.code], binding.limit));
        }
        return value;
    }

    InputMap::Gamepad* InputMap::FindGamepad(SDL_JoystickID id) {
        const auto it = eastl::find_if(_gamepads.begin(), _gamepads.end(), [id](const Gamepad& pad) { return pad.id == id; });
        return id != 0 && it != _gamepads.end() ? it : nullptr;
    }

    InputMap::Gamepad* InputMap::TakeGamepad(SDL_JoystickID id) {
        if (id == 0) {
            return nullptr;
        }
        if (Gamepad* const known = FindGamepad(id)) {
            return known;
        }
        const auto free = eastl::find_if(_gamepads.begin(), _gamepads.end(), [](const Gamepad& pad) { return pad.id == 0; });
        if (free == _gamepads.end()) {
            return nullptr;
        }
        free->id = id;
        return free;
    }

    void InputMap::Commit() {
        // A place that holds nothing is free again, so pads that come and go never use up the places
        for (Gamepad& pad : _gamepads) {
            if (pad.buttons == 0 && eastl::all_of(pad.axes.begin(), pad.axes.end(), [](float value) { return value == 0.0f; })) {
                pad.id = 0;
            }
        }

        for (ActionState& action : _actions) {
            action.wasDown = action.down;
            action.down = action.injected;
        }
        for (AxisState& axis : _axes) {
            axis.value = axis.injected;
        }
        for (const PointerHold& hold : _pointerHolds) {
            if (hold.toAxis) {
                TakeLarger(_axes[hold.target].value, hold.value);
            } else {
                _actions[hold.target].down = true;
            }
        }
        for (const Binding& binding : _bindings) {
            if (binding.toAxis) {
                TakeLarger(_axes[binding.target].value, ValueOf(binding));
            } else {
                _actions[binding.target].down |= IsBindingDown(binding);
            }
        }

        // A local list: a handler may feed the map, release it or rebuild it
        FixedVector<PoolString, kMaxNames> pressed;
        for (size_t i = 0; i < _actions.size(); ++i) {
            if (_actions[i].down && !_actions[i].wasDown) {
                pressed.push_back(_actionNames[i]);
            }
        }
        for (const PoolString name : pressed) {
            InputEvents::ActionEvent::Emit(name);
        }
    }

}  // namespace BECore
