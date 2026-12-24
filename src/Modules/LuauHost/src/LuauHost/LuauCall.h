#pragma once

#include <BECore/Scripting/ScriptValue.h>
#include <BECore/Types/Types.h>

struct lua_State;

/// What the members of LuauBinding share, in whichever file they are, to read their arguments and refuse a call
namespace BECore::LuauCall {

    /// Pushes `chunk:line: code: message`, the line being the script's that called, and returns @p raise, what makes the shell raise it
    int PushError(lua_State* state, int raise, ScriptStatus code, StringView message);

    /// The text in the slot when it is a string; a number is not taken for one
    [[nodiscard]] Optional<StringView> ToText(lua_State* state, int index);

}  // namespace BECore::LuauCall
