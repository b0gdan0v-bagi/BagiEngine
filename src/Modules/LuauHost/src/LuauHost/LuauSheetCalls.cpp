// The members of LuauBinding behind `bagi.sheet`
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Values/Sheet/SheetLibrary.h>
#include <LuauHost/LuauBinding.h>
#include <LuauHost/LuauCall.h>
#include <lua.h>

namespace BECore {

    namespace {

        using LuauCall::PushError;
        using LuauCall::ToText;

        /// The row the path in the first slot names, or null with the error pushed
        const SheetRow* FindSheetRow(lua_State* state, int raise, StringView call) {
            const Optional<StringView> path = ToText(state, 1);
            if (!path) {
                PushError(state, raise, ScriptStatus::bad_arguments, Format("{} takes the name of a value, <Sheet>.<name>", call));
                return nullptr;
            }
            const auto row = CoreManager::GetSheets().FindRow(*path);
            if (!row.has_value()) {
                PushError(state, raise, ScriptStatus::not_found, row.error());
                return nullptr;
            }
            return *row;
        }

        /// Sets the field @p key of the table on top to the table of @p limit; nothing for no limit
        void SetLimit(lua_State* state, const char* key, const Optional<SheetLimit>& limit) {
            if (!limit) {
                return;
            }
            lua_createtable(state, 0, 4);
            lua_pushnumber(state, limit->bound);
            lua_setfield(state, -2, "bound");
            lua_pushnumber(state, limit->margin);
            lua_setfield(state, -2, "margin");
            lua_pushboolean(state, limit->ok);
            lua_setfield(state, -2, "ok");
            if (limit->factor) {
                lua_pushnumber(state, *limit->factor);
                lua_setfield(state, -2, "factor");
            }
            lua_setfield(state, -2, key);
        }

    }  // namespace

    int LuauBinding::SheetGet(lua_State* state) {
        const SheetRow* row = FindSheetRow(state, kRaise, "bagi.sheet.get");
        if (row == nullptr) {
            return kRaise;
        }
        lua_pushnumber(state, row->value);
        return 1;
    }

    int LuauBinding::SheetCheck(lua_State* state) {
        const SheetRow* row = FindSheetRow(state, kRaise, "bagi.sheet.check");
        if (row == nullptr) {
            return kRaise;
        }
        lua_createtable(state, 0, 3);
        lua_pushboolean(state, (!row->min || row->min->ok) && (!row->max || row->max->ok));
        lua_setfield(state, -2, "ok");
        SetLimit(state, "min", row->min);
        SetLimit(state, "max", row->max);
        return 1;
    }

}  // namespace BECore
