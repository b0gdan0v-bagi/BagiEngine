#include "LuauCall.h"

#include <lua.h>
#include <lualib.h>

namespace BECore::LuauCall {

    int PushError(lua_State* state, int raise, ScriptStatus code, StringView message) {
        luaL_where(state, 1);
        const String text = Format("{}: {}", EnumUtils<ScriptStatus>::ToString(code), message);
        lua_pushlstring(state, text.data(), text.size());
        lua_concat(state, 2);
        return raise;
    }

    Optional<StringView> ToText(lua_State* state, int index) {
        if (lua_type(state, index) != LUA_TSTRING) {
            return std::nullopt;
        }
        size_t size = 0;
        const char* text = lua_tolstring(state, index, &size);
        return StringView(text, size);
    }

}  // namespace BECore::LuauCall
