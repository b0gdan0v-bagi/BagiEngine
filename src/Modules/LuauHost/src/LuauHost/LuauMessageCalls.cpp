// The methods of an instance by which the scripts of one scene talk to each other

#include <LuauHost/LuauBinding.h>
#include <LuauHost/LuauCall.h>
#include <LuauHost/LuauValues.h>
#include <LuauHost/LuauVm.h>
#include <LuauHost/ScriptMessages.h>
#include <LuauHost/ScriptNodes.h>
#include <lua.h>
#include <lualib.h>

namespace BECore {

    namespace {

        using LuauCall::PushError;
        using LuauCall::ToText;

        bool IsEventName(const Optional<StringView>& name) {
            return name && !name->empty() && name->size() <= kMaxScriptEventNameBytes;
        }

    }  // namespace

    int LuauBinding::Listen(lua_State* state) {
        const Optional<StringView> name = ToText(state, 2);
        if (!lua_istable(state, 1) || !IsEventName(name) || !lua_isfunction(state, 3)) {
            return PushError(state, kRaise, ScriptStatus::bad_arguments, Format("self:listen takes the name of an event, a text of 1 to {} bytes, then a function", kMaxScriptEventNameBytes));
        }
        const auto instance = static_cast<uint32_t>(lua_tonumber(state, lua_upvalueindex(1)));
        LuauRef handler(lua_mainthread(state), lua_ref(state, 3));
        if (const auto listening = _instances->Listen(instance, *name, std::move(handler)); !listening) {
            return PushError(state, kRaise, listening.error().code, listening.error().message);
        }
        return 0;
    }

    int LuauBinding::Emit(lua_State* state) {
        const Optional<StringView> name = ToText(state, 2);
        if (!lua_istable(state, 1) || !IsEventName(name)) {
            return PushError(state, kRaise, ScriptStatus::bad_arguments, Format("self:emit takes the name of an event, a text of 1 to {} bytes, then what to send", kMaxScriptEventNameBytes));
        }
        const auto instance = static_cast<uint32_t>(lua_tonumber(state, lua_upvalueindex(1)));
        constexpr int kFirstSent = 3;
        const LuauArguments arguments{kFirstSent, lua_gettop(state) - kFirstSent + 1};
        if (const auto emitted = _instances->Emit(instance, *name, arguments); !emitted) {
            return PushError(state, kRaise, emitted.error().code, emitted.error().message);
        }
        return 0;
    }

    int LuauBinding::NodeCall(lua_State* state) {
        const auto* id = static_cast<const uint64_t*>(lua_touserdatatagged(state, 1, kLuauNodeTag));
        const Optional<StringView> method = ToText(state, 2);
        if (id == nullptr || !method) {
            return PushError(state, kRaise, ScriptStatus::bad_arguments, "node:call takes the name of a function of the node's script, then its arguments: node:call(name, ...)");
        }
        constexpr int kFirstSent = 3;
        return CallOnNode(state, *id, std::nullopt, *method, kFirstSent);
    }

    int LuauBinding::NodeCallScript(lua_State* state) {
        const auto* id = static_cast<const uint64_t*>(lua_touserdatatagged(state, 1, kLuauNodeTag));
        const Optional<StringView> script = ToText(state, 2);
        const Optional<StringView> method = ToText(state, 3);
        if (id == nullptr || !script || !method) {
            return PushError(state, kRaise, ScriptStatus::bad_arguments,
                             "node:callScript takes the path of a script of the node and the name of a function of it, then its arguments: node:callScript(script, name, ...)");
        }
        constexpr int kFirstSent = 4;
        return CallOnNode(state, *id, script, *method, kFirstSent);
    }

    int LuauBinding::CallOnNode(lua_State* state, uint64_t node, Optional<StringView> script, StringView method, int firstSent) {
        const LuauArguments arguments{firstSent, lua_gettop(state) - firstSent + 1};
        const auto returned = _instances->GetNodeHost()->CallScript(node, script, method, arguments);
        if (!returned) {
            return PushError(state, kRaise, returned.error().code, returned.error().message);
        }
        return *returned;
    }

}  // namespace BECore
