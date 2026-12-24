// The members of LuauBinding behind `bagi.turn`: quaternions made from degrees, so that a script needs no quaternion math of its own
#include <BECore/Math/QuatDegrees.h>
#include <BECore/Scripting/ScriptTurn.h>
#include <LuauHost/LuauBinding.h>
#include <LuauHost/LuauCall.h>
#include <LuauHost/LuauValues.h>
#include <cmath>
#include <lua.h>

namespace BECore {

    namespace {

        using LuauCall::PushError;

        /// The quaternion table in the slot
        Optional<Quat> ToQuat(lua_State* state, int index) {
            const auto value = ReadLuauValue(state, index, MathType::Quat);
            const Quat* quat = value ? std::get_if<Quat>(&*value) : nullptr;
            return quat != nullptr ? Optional<Quat>(*quat) : std::nullopt;
        }

        int PushQuat(lua_State* state, const Quat& quat) {
            // A math value of floats is always a table a script can hold
            static_cast<void>(PushLuauValue(state, ScriptValue(quat)));
            return 1;
        }

    }  // namespace

    int LuauBinding::TurnOf(lua_State* state) {
        const auto value = ReadLuauValue(state, 1, std::nullopt);
        if (value) {
            if (const auto turn = ReadScriptTurn(*value); turn && *turn) {
                return PushQuat(state, **turn);
            }
        }
        return PushError(state, kRaise, ScriptStatus::bad_arguments, "bagi.turn.of takes finite degrees: a number (about Z) or a vector of the angles x, y, z");
    }

    int LuauBinding::TurnAbout(lua_State* state) {
        const float* axis = lua_tovector(state, 1);
        const bool number = lua_type(state, 2) == LUA_TNUMBER;
        const double degrees = number ? lua_tonumber(state, 2) : 0.0;
        // Written so that a NaN is refused too
        if (axis == nullptr || !number || !(std::abs(degrees) <= static_cast<double>(std::numeric_limits<float>::max())) || !std::isfinite(axis[0]) || !std::isfinite(axis[1]) ||
            !std::isfinite(axis[2])) {
            return PushError(state, kRaise, ScriptStatus::bad_arguments, "bagi.turn.about takes an axis (a finite vector) and finite degrees");
        }
        return PushQuat(state, QuatFromAxisDegrees({axis[0], axis[1], axis[2]}, static_cast<float>(degrees)));
    }

    int LuauBinding::TurnMul(lua_State* state) {
        const Optional<Quat> a = ToQuat(state, 1);
        const Optional<Quat> b = ToQuat(state, 2);
        if (!a || !b) {
            return PushError(state, kRaise, ScriptStatus::bad_arguments, "bagi.turn.mul takes two quaternions, each a table x, y, z, w");
        }
        return PushQuat(state, ComposeTurns(*a, *b));
    }

}  // namespace BECore
