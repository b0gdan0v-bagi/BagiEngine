// The members of LuauBinding behind `bagi.store`
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Save/ScriptStore.h>
#include <LuauHost/LuauBinding.h>
#include <LuauHost/LuauCall.h>
#include <lua.h>

namespace BECore {

    namespace {

        using LuauCall::PushError;
        using LuauCall::ToText;

        /// The value in the slot as the store takes it; nothing for a type the store does not keep
        Optional<ScriptStoreArgument> ToStoreArgument(lua_State* state, int index) {
            switch (lua_type(state, index)) {
                case LUA_TBOOLEAN:
                    return ScriptStoreArgument(lua_toboolean(state, index) != 0);
                case LUA_TNUMBER:
                    return ScriptStoreArgument(lua_tonumber(state, index));
                case LUA_TSTRING:
                    return ScriptStoreArgument(*ToText(state, index));
                default:
                    return std::nullopt;
            }
        }

        void PushStoreValue(lua_State* state, const ScriptStoreValue& value) {
            std::visit(Overload{[state](bool stored) { lua_pushboolean(state, stored); }, [state](double stored) { lua_pushnumber(state, stored); },
                                [state](const String& stored) { lua_pushlstring(state, stored.data(), stored.size()); }},
                       value);
        }

    }  // namespace

    int LuauBinding::StoreGet(lua_State* state) {
        const Optional<StringView> name = ToText(state, 1);
        if (!name || name->empty()) {
            return PushError(state, kRaise, ScriptStatus::bad_arguments, "bagi.store.get takes the name of a value and, if wanted, a default");
        }
        if (const ScriptStoreValue* value = CoreManager::GetScriptStore().Get(*name)) {
            PushStoreValue(state, *value);
        } else if (lua_gettop(state) >= 2) {
            lua_pushvalue(state, 2);
        } else {
            lua_pushnil(state);
        }
        return 1;
    }

    int LuauBinding::StoreSet(lua_State* state) {
        const Optional<StringView> name = ToText(state, 1);
        const bool removes = lua_gettop(state) >= 2 && lua_isnil(state, 2);
        const Optional<ScriptStoreArgument> value = ToStoreArgument(state, 2);
        if (!name || name->empty() || (!value && !removes)) {
            return PushError(state, kRaise, ScriptStatus::bad_arguments, "bagi.store.set takes a name and a boolean, a number, a text or nil");
        }
        if (removes) {
            CoreManager::GetScriptStore().Remove(*name);
            return 0;
        }
        const auto set = CoreManager::GetScriptStore().Set(*name, *value);
        if (set) {
            return 0;
        }
        const ScriptStoreRefusal refusal = set.error();
        if (refusal == ScriptStoreRefusal::NotFinite) {
            return PushError(state, kRaise, ScriptStatus::bad_arguments, "bagi.store.set keeps finite numbers only");
        }
        return PushError(state, kRaise, ScriptStatus::limit_exceeded,
                         Format("bagi.store keeps {} values, names of {} bytes and texts of {} bytes: {}", ScriptStoreLimits::kMaxValues, ScriptStoreLimits::kMaxNameBytes,
                                ScriptStoreLimits::kMaxTextBytes, EnumUtils<ScriptStoreRefusal>::ToString(refusal)));
    }

    int LuauBinding::StoreClear(lua_State*) {
        CoreManager::GetScriptStore().Clear();
        return 0;
    }

}  // namespace BECore
