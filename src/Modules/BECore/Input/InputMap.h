#pragma once

#include <BECore/Input/FingerPointers.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <Events/SubscriptionHolder.h>
#include <SDL3/SDL_gamepad.h>
#include <SDL3/SDL_keycode.h>
#include <SDL3/SDL_scancode.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    class IInputObserver;

    namespace ConfigEvents {
        struct ConfigChangedEvent;
    }  // namespace ConfigEvents

    struct InputActions;

    /// Who holds a key: the machine's keyboard or a client of the control API, each released on its own
    CORE_ENUM(InputSource, uint8_t, Device, Control)

    /// What a row of the bindings reads
    CORE_ENUM(InputBindingKind, uint8_t, Key, Mouse, Button, Axis, MouseMovement)

    /**
     * @brief What is held right now, by action and axis name, from the bindings of `InputActions`. `CoreManager::GetInputMap()`. Main thread only
     *
     * A feed (the Set* methods) stores the physical state first and only then emits `InputEvents::ActionEvent` for each action that went from up to
     * down, so a handler may feed, ReleaseAll() or Reload() the map. It applies no gate: who feeds it decides what reaches the game.
     * The contract: `CLAUDE.md` of this folder, "Input actions".
     */
    class InputMap : public SubscriptionHolder {
    public:
        /// How many gamepads hold state at once; all of them feed the same actions
        static constexpr size_t kMaxGamepads = 8;
        /// How many actions, and how many axes, the bindings may name; a row of a further name is bad
        static constexpr size_t kMaxNames = 128;
        /// How many holds of on-screen controls there are at once, one per pointer and name; a further one is not taken
        static constexpr size_t kMaxPointerHolds = 32;

        InputMap();

        /// The bindings of the config `InputActions`, none without one; what was held is released
        void Reload();
        /// Takes @p bindings instead of the config's, until the next Reload()
        void SetBindings(const InputActions& bindings);

        /// The door of a key that goes down, for the window and the control API: the text focus is asked first, then an Escape closes the top window of
        /// the UI; a key nobody took reaches the map and then `SDLEvents::KeyDownEvent`, whose handlers see the new state. A repeat presses nothing
        void DispatchKeyDown(SDL_Scancode scancode, SDL_Keycode key, SDL_Keymod mod, bool repeat, InputSource source = InputSource::Device);
        /// Releases the key, then emits `SDLEvents::KeyUpEvent`; the text focus takes no key up
        void DispatchKeyUp(SDL_Scancode scancode, SDL_Keycode key, SDL_Keymod mod, InputSource source = InputSource::Device);

        /// Tells @p observer of the keys of the two doors above that come from the machine and of the mouse movement added, null for nobody
        void SetObserver(IInputObserver* observer) {
            _observer = observer;
        }

        /// The held state alone, with no text focus and no raw event
        void SetKey(SDL_Scancode scancode, bool down, InputSource source = InputSource::Device);
        /// @p button is SDL's; a finger (`which` of FingerPointers) holds apart from the mouse
        void SetMouseButton(uint8_t button, uint32_t which, bool down);
        void SetGamepadButton(SDL_JoystickID pad, SDL_GamepadButton button, bool down);
        /// @p value in [-1, 1], a trigger in [0, 1]
        void SetGamepadAxis(SDL_JoystickID pad, SDL_GamepadAxis axis, float value);
        /// The pad is gone: what it held is released
        void RemoveGamepad(SDL_JoystickID pad);

        /// Holds or releases an action beside its bindings (the control API); nothing for a name that is not mapped
        void SetInjectedAction(PoolString action, bool down);
        /// Emits the action once without holding it, nothing while it is down. False for a name that is not mapped, which emits nothing
        bool PressAction(PoolString action);
        /// @p value in [-1, 1] competes with the bindings of the axis, 0 takes it back; nothing for a name that is not mapped or a mouse axis
        void SetInjectedAxis(PoolString axis, float value);

        /// Holds or releases an action for the on-screen control under the pointer @p which, beside the bindings and the injected state; nothing for a name that is not mapped
        void SetPointerAction(uint32_t which, PoolString action, bool down);
        /// @p value in [-1, 1] competes with the other holders of the axis, 0 takes it back; nothing for a name that is not mapped or a mouse axis
        void SetPointerAxis(uint32_t which, PoolString axis, float value);
        /// Releases what the pointer @p which holds through SetPointerAction() and SetPointerAxis(), as its left up in SetMouseButton() does
        void ReleasePointer(uint32_t which);
        /// The same for every pointer
        void ReleasePointers();
        /// Moves at each release of all pointers (ReleasePointers(), ReleaseAll()): a control that held before one holds nothing since
        [[nodiscard]] uint32_t GetPointerReleaseCount() const {
            return _pointerReleaseCount;
        }

        /// Adds mouse movement in window units, +y down, to what the next LatchMouseMovement() takes
        void AddMouseMovement(float dx, float dy);
        /// Once per game frame: the mouse axes read what was added since the last call, until the next one
        void LatchMouseMovement();

        /// Forgets everything held and every movement, emitting nothing
        void ReleaseAll();

        [[nodiscard]] bool IsDown(PoolString action) const;
        /// In [-1, 1], but a mouse axis is the movement of the last game frame times the sensitivity, not clamped; 0 for a name that is not mapped
        [[nodiscard]] float GetAxis(PoolString axis) const;
        [[nodiscard]] bool HasAction(PoolString action) const;
        [[nodiscard]] bool HasAxis(PoolString axis) const;
        /// Whether the bindings give the axis @p axis to the movement of the mouse
        [[nodiscard]] bool IsMouseAxis(PoolString axis) const;
        /// Whether a key binding of @p scancode drives the action or the axis @p name
        [[nodiscard]] bool IsBoundToKey(PoolString name, SDL_Scancode scancode) const;
        /// Some action is down, some axis is off 0 or mouse movement waits for its frame
        [[nodiscard]] bool IsAnyHeld() const;

        /// The mapped names in the order of the bindings. Valid until the next Reload() or SetBindings()
        [[nodiscard]] const Vector<PoolString>& GetActions() const {
            return _actionNames;
        }
        [[nodiscard]] const Vector<PoolString>& GetAxes() const {
            return _axisNames;
        }

    private:
        /// One row of the bindings, its names resolved
        struct Binding {
            InputBindingKind kind = InputBindingKind::Key;
            bool toAxis = false;
            uint16_t target = 0;  // the place in _actions, or in _axes with toAxis
            int code = 0;         // scancode, mouse button, gamepad button or axis, side of the movement; the positive one of a pair
            int negative = 0;     // the other one of an axis pair, kNoCode for none
            float limit = 0.0f;   // the threshold of an action, the deadzone of a stick axis, the sensitivity of mouse movement
        };

        struct ActionState {
            bool injected = false;
            bool down = false;
            bool wasDown = false;  // of the Commit() in progress
        };

        struct AxisState {
            float injected = 0.0f;
            float value = 0.0f;
            bool fromMouse = false;  // of the bindings, so ReleaseAll() keeps it
        };

        struct PointerHold {
            uint32_t which = 0;
            uint16_t target = 0;  // the place in _actions, or in _axes with toAxis
            bool toAxis = false;
            float value = 0.0f;  // of an axis
        };

        struct Gamepad {
            SDL_JoystickID id = 0;  // 0: a free place
            uint32_t buttons = 0;
            Array<float, SDL_GAMEPAD_AXIS_COUNT> axes{};
        };

        static constexpr size_t kMouseButtons = 3;

        static constexpr int kNoCode = -1;
        static constexpr size_t kMovementSides = 2;  // x, then y

        void OnConfigChanged(const ConfigEvents::ConfigChangedEvent& event);

        void AddActionRows(const InputActions& bindings);
        void AddAxisRows(const InputActions& bindings);

        [[nodiscard]] bool IsCodeHeld(InputBindingKind kind, int code) const;
        [[nodiscard]] bool IsBindingDown(const Binding& binding) const;
        [[nodiscard]] float ValueOf(const Binding& binding) const;
        [[nodiscard]] Gamepad* FindGamepad(SDL_JoystickID id);
        [[nodiscard]] Gamepad* TakeGamepad(SDL_JoystickID id);

        /// A @p value of 0 takes the hold back
        void SetPointerHold(uint32_t which, bool toAxis, size_t target, float value);
        /// False when @p which held nothing. No Commit()
        bool ErasePointerHolds(uint32_t which);

        /// Works out what is down from what is held, then emits for the actions that just went down
        void Commit();

        Vector<Binding> _bindings;
        Vector<PoolString> _actionNames;  // parallel to _actions
        Vector<PoolString> _axisNames;    // parallel to _axes
        Vector<ActionState> _actions;
        Vector<AxisState> _axes;

        Array<uint8_t, SDL_SCANCODE_COUNT> _keys{};  // a bit per InputSource
        Array<uint16_t, kMouseButtons> _mouse{};     // bit 0 the mouse, then a bit per finger and one for the synthesized touch
        Array<Gamepad, kMaxGamepads> _gamepads{};
        FixedVector<PointerHold, kMaxPointerHolds> _pointerHolds;
        uint32_t _pointerReleaseCount = 0;
        Array<float, kMovementSides> _pendingMovement{};  // added since the last latch
        Array<float, kMovementSides> _movement{};         // what the mouse axes read in this game frame
        IInputObserver* _observer = nullptr;
    };

}  // namespace BECore
