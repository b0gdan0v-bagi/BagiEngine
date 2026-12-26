#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>

namespace BECore {

    /// One source of an action; exactly one of `key`, `mouse`, `button` and `gamepadAxis` (`CLAUDE.md`, "Input actions")
    struct InputActionRow {
        BE_CLASS(InputActionRow)

        BE_REFLECT_FIELD PoolString _action;
        BE_REFLECT_FIELD String _key;
        BE_REFLECT_FIELD String _mouse;
        BE_REFLECT_FIELD String _button;
        BE_REFLECT_FIELD String _gamepadAxis;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(range(-1, 1), tooltip("How far gamepadAxis goes to press the action; the sign is the direction")) float _threshold = 0.5f;
    };

    /// One source of an axis: a pair of keys, a pair of gamepad buttons, a gamepad axis or the movement of the mouse (`CLAUDE.md`, "Input actions")
    struct InputAxisRow {
        BE_CLASS(InputAxisRow)

        BE_REFLECT_FIELD PoolString _axis;
        BE_REFLECT_FIELD String _negativeKey;
        BE_REFLECT_FIELD String _positiveKey;
        BE_REFLECT_FIELD String _negativeButton;
        BE_REFLECT_FIELD String _positiveButton;
        BE_REFLECT_FIELD String _gamepadAxis;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(range(0, 1), tooltip("The part of gamepadAxis around its rest that reads as 0")) float _deadzone = 0.2f;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(tooltip("x or y: the axis reads how far the mouse moved along it in the last frame, +y down")) String _mouse;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(tooltip("What the mouse movement is multiplied by; negative inverts, not 0")) float _sensitivity = 1.0f;
    };

    /// The root of config/InputActions.xml, which a game's file replaces whole
    struct InputActions {
        BE_CLASS(InputActions)

        BE_REFLECT_FIELD Vector<InputActionRow> _actions;
        BE_REFLECT_FIELD Vector<InputAxisRow> _axes;
    };

}  // namespace BECore
