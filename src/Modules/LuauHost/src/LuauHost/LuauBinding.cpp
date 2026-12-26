#include "LuauBinding.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/CursorCapture.h>
#include <BECore/Input/InputMap.h>
#include <BECore/Reflection/MethodCall.h>
#include <BECore/Reflection/PropertyPath.h>
#include <BECore/Reflection/ReaderLimits.h>
#include <BECore/Reflection/TypeRegistry.h>
#include <BECore/Save/ScriptStore.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/UI/UIChartData.h>
#include <BECore/UI/UIElement.h>
#include <BECore/UI/UITextEdit.h>
#include <BECore/UI/UIVars.h>
#include <LuauHost/LuauCall.h>
#include <LuauHost/LuauLimits.h>
#include <LuauHost/LuauValues.h>
#include <LuauHost/LuauVm.h>
#include <LuauHost/ScriptNodes.h>
#include <cmath>
#include <lua.h>
#include <lualib.h>
#include <new>

namespace BECore {

    namespace {

        using LuauCall::PushError;
        using LuauCall::ToText;

        /// Arguments of a method call that need no heap
        constexpr size_t kInlineArguments = 8;

        constexpr const char* kObjectMetaName = "bagi.object";
        constexpr const char* kNodeMetaName = "bagi.node";

        int PushNameRefused(lua_State* state, int raise, StringView what) {
            return PushError(
                state, raise, ScriptStatus::limit_exceeded,
                Format("a new {} name is at most {} bytes, and the new names of one scene at most {} bytes in all", what, ReaderLimits::kMaxPoolStringBytes, ScriptHost::kMaxInternedBytes));
        }

        /// The store of the chart data refuses a new series only when it is full
        int PushTooManySeries(lua_State* state, int raise) {
            return PushError(state, raise, ScriptStatus::limit_exceeded, Format("there are at most {} chart series", UIChartData::kMaxSeries));
        }

        /// The number in the slot when it is one with no fraction
        Optional<double> ToWholeNumber(lua_State* state, int index) {
            if (lua_type(state, index) != LUA_TNUMBER) {
                return std::nullopt;
            }
            const double number = lua_tonumber(state, index);
            return std::isfinite(number) && number == std::floor(number) ? Optional<double>(number) : std::nullopt;
        }

        /// The key in the slot as a message shows it
        String ShownKey(lua_State* state, int index) {
            if (const Optional<StringView> key = ToText(state, index)) {
                return ShownName(*key);
            }
            return Format("<a {}>", lua_typename(state, lua_type(state, index)));
        }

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

        /// The number of the node value in the slot, or null when it holds none
        const uint64_t* ToNode(lua_State* state, int index) {
            return static_cast<const uint64_t*>(lua_touserdatatagged(state, index, kLuauNodeTag));
        }

        /// The node value or the path in the slot; empty for anything else
        Optional<ScriptNodeRef> ToNodeRef(lua_State* state, int index) {
            if (const uint64_t* node = ToNode(state, index)) {
                return ScriptNodeRef(std::in_place_type<uint64_t>, *node);
            }
            if (const Optional<StringView> path = ToText(state, index)) {
                return ScriptNodeRef(std::in_place_type<StringView>, *path);
            }
            return std::nullopt;
        }

        /// The optional text in the slot; false when there is something else there
        bool ReadOptionalText(lua_State* state, int index, Optional<StringView>& text) {
            if (lua_isnoneornil(state, index)) {
                return true;
            }
            text = ToText(state, index);
            return text.has_value();
        }

        constexpr StringView kScriptFileNotText = "the script of a component is named by the path of its file";

        int PushStaleNode(lua_State* state, int raise) {
            return PushError(state, raise, ScriptStatus::stale_handle, "the node has been removed; only `exists` may be asked of it");
        }

        const TypeDesc& ValueTypeOf(const TypeDesc& type) {
            return type.kind == TypeKind::Optional ? *type.element : type;
        }

    }  // namespace

    template <int (LuauBinding::*TImpl)(lua_State*)>
    int LuauBinding::Shell(lua_State* state) {
        auto* binding = static_cast<LuauBinding*>(lua_callbacks(state)->userdata);
        lua_State* const outer = std::exchange(binding->_running, state);
        // The members hold C++ objects, which a refused allocation would jump over
        const bool enforced = binding->_guard.Suspend();
        const int results = (binding->*TImpl)(state);
        binding->_guard.Resume(enforced);
        binding->_running = outer;
        if (results == kRaise) {
            lua_error(state);
        }
        return results;
    }

    void LuauBinding::Install(lua_State* state) {
        lua_callbacks(state)->userdata = this;

        lua_createtable(state, 0, 3);
        lua_pushcfunction(state, &Shell<&LuauBinding::Index>, "bagi.__index");
        lua_setfield(state, -2, "__index");
        lua_pushcfunction(state, &Shell<&LuauBinding::NewIndex>, "bagi.__newindex");
        lua_setfield(state, -2, "__newindex");
        // A script gets this name and not the metatable, so the metamethods run only on objects
        lua_pushstring(state, kObjectMetaName);
        lua_setfield(state, -2, "__metatable");
        _metatable = lua_ref(state, -1);
        lua_pop(state, 1);

        lua_createtable(state, 0, 0);
        _objects = lua_ref(state, -1);
        lua_pop(state, 1);

        lua_createtable(state, 0, 4);
        lua_pushcfunction(state, &Shell<&LuauBinding::Root>, "bagi.root");
        lua_setfield(state, -2, "root");
        lua_pushcfunction(state, &Shell<&LuauBinding::Get>, "bagi.get");
        lua_setfield(state, -2, "get");
        lua_pushcfunction(state, &Shell<&LuauBinding::Set>, "bagi.set");
        lua_setfield(state, -2, "set");
        lua_createtable(state, 0, 3);
        lua_pushcfunction(state, &Shell<&LuauBinding::StoreGet>, "bagi.store.get");
        lua_setfield(state, -2, "get");
        lua_pushcfunction(state, &Shell<&LuauBinding::StoreSet>, "bagi.store.set");
        lua_setfield(state, -2, "set");
        lua_pushcfunction(state, &Shell<&LuauBinding::StoreClear>, "bagi.store.clear");
        lua_setfield(state, -2, "clear");
        // The sandbox freezes the tables that are globals, not a table inside one
        lua_setreadonly(state, -1, true);
        lua_setfield(state, -2, "store");
        lua_setglobal(state, "bagi");

        lua_createtable(state, 0, 4);
        lua_pushcfunction(state, &Shell<&LuauBinding::InputDown>, "input.down");
        lua_setfield(state, -2, "down");
        lua_pushcfunction(state, &Shell<&LuauBinding::InputAxis>, "input.axis");
        lua_setfield(state, -2, "axis");
        lua_pushcfunction(state, &Shell<&LuauBinding::InputCaptureCursor>, "input.captureCursor");
        lua_setfield(state, -2, "captureCursor");
        lua_pushcfunction(state, &Shell<&LuauBinding::InputReleaseCursor>, "input.releaseCursor");
        lua_setfield(state, -2, "releaseCursor");
        lua_setglobal(state, "input");

        lua_getglobal(state, "bagi");
        lua_createtable(state, 0, 2);
        lua_pushcfunction(state, &Shell<&LuauBinding::VarsGet>, "bagi.vars.get");
        lua_setfield(state, -2, "get");
        lua_pushcfunction(state, &Shell<&LuauBinding::VarsSet>, "bagi.vars.set");
        lua_setfield(state, -2, "set");
        // The sandbox freezes only the tables that are globals
        lua_setreadonly(state, -1, true);
        lua_setfield(state, -2, "vars");

        lua_createtable(state, 0, 4);
        lua_pushcfunction(state, &Shell<&LuauBinding::AudioVolume>, "bagi.audio.volume");
        lua_setfield(state, -2, "volume");
        lua_pushcfunction(state, &Shell<&LuauBinding::AudioSetVolume>, "bagi.audio.setVolume");
        lua_setfield(state, -2, "setVolume");
        lua_pushcfunction(state, &Shell<&LuauBinding::AudioMuted>, "bagi.audio.muted");
        lua_setfield(state, -2, "muted");
        lua_pushcfunction(state, &Shell<&LuauBinding::AudioSetMuted>, "bagi.audio.setMuted");
        lua_setfield(state, -2, "setMuted");
        lua_setreadonly(state, -1, true);
        lua_setfield(state, -2, "audio");

        lua_createtable(state, 0, 2);
        lua_pushcfunction(state, &Shell<&LuauBinding::ThemeGet>, "bagi.theme.get");
        lua_setfield(state, -2, "get");
        lua_pushcfunction(state, &Shell<&LuauBinding::ThemeSet>, "bagi.theme.set");
        lua_setfield(state, -2, "set");
        lua_setreadonly(state, -1, true);
        lua_setfield(state, -2, "theme");

        lua_createtable(state, 0, 2);
        lua_pushcfunction(state, &Shell<&LuauBinding::QualityGet>, "bagi.quality.get");
        lua_setfield(state, -2, "get");
        lua_pushcfunction(state, &Shell<&LuauBinding::QualitySet>, "bagi.quality.set");
        lua_setfield(state, -2, "set");
        lua_setreadonly(state, -1, true);
        lua_setfield(state, -2, "quality");

        lua_pushcfunction(state, &Shell<&LuauBinding::TakeBack>, "bagi.takeBack");
        lua_setfield(state, -2, "takeBack");

        lua_createtable(state, 0, 3);
        lua_pushcfunction(state, &Shell<&LuauBinding::TurnOf>, "bagi.turn.of");
        lua_setfield(state, -2, "of");
        lua_pushcfunction(state, &Shell<&LuauBinding::TurnAbout>, "bagi.turn.about");
        lua_setfield(state, -2, "about");
        lua_pushcfunction(state, &Shell<&LuauBinding::TurnMul>, "bagi.turn.mul");
        lua_setfield(state, -2, "mul");
        lua_setreadonly(state, -1, true);
        lua_setfield(state, -2, "turn");

        lua_createtable(state, 0, 5);
        lua_pushcfunction(state, &Shell<&LuauBinding::ChartsAdd>, "bagi.charts.add");
        lua_setfield(state, -2, "add");
        lua_pushcfunction(state, &Shell<&LuauBinding::ChartsLimit>, "bagi.charts.limit");
        lua_setfield(state, -2, "limit");
        lua_pushcfunction(state, &Shell<&LuauBinding::ChartsClear>, "bagi.charts.clear");
        lua_setfield(state, -2, "clear");
        lua_pushcfunction(state, &Shell<&LuauBinding::ChartsGrid>, "bagi.charts.grid");
        lua_setfield(state, -2, "grid");
        lua_pushcfunction(state, &Shell<&LuauBinding::ChartsCell>, "bagi.charts.cell");
        lua_setfield(state, -2, "cell");
        lua_setreadonly(state, -1, true);
        lua_setfield(state, -2, "charts");
        lua_pop(state, 1);

        InstallNodes(state);
    }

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

    int LuauBinding::InputDown(lua_State* state) {
        const Optional<StringView> name = ToText(state, 2);
        if (!lua_istable(state, 1) || !name) {
            return PushError(state, kRaise, ScriptStatus::bad_arguments, "input:down takes the name of an action");
        }
        const InputMap& map = CoreManager::GetInputMap();
        // Found, never interned: a script could fill the pool with names that are mapped to nothing
        const Optional<PoolString> action = PoolString::Find(*name);
        if (!action || !map.HasAction(*action)) {
            return PushError(state, kRaise, ScriptStatus::not_found, Format("there is no action '{}'", ShownName(*name)));
        }
        lua_pushboolean(state, map.IsDown(*action));
        return 1;
    }

    int LuauBinding::InputAxis(lua_State* state) {
        const Optional<StringView> name = ToText(state, 2);
        if (!lua_istable(state, 1) || !name) {
            return PushError(state, kRaise, ScriptStatus::bad_arguments, "input:axis takes the name of an axis");
        }
        const InputMap& map = CoreManager::GetInputMap();
        const Optional<PoolString> axis = PoolString::Find(*name);
        if (!axis || !map.HasAxis(*axis)) {
            return PushError(state, kRaise, ScriptStatus::not_found, Format("there is no axis '{}'", ShownName(*name)));
        }
        lua_pushnumber(state, map.GetAxis(*axis));
        return 1;
    }

    int LuauBinding::InputCaptureCursor(lua_State* state) {
        if (!lua_istable(state, 1)) {
            return PushError(state, kRaise, ScriptStatus::bad_arguments, "input:captureCursor is called with ':'");
        }
        CoreManager::GetCursorCapture().Request(true);
        return 0;
    }

    int LuauBinding::InputReleaseCursor(lua_State* state) {
        if (!lua_istable(state, 1)) {
            return PushError(state, kRaise, ScriptStatus::bad_arguments, "input:releaseCursor is called with ':'");
        }
        CoreManager::GetCursorCapture().Request(false);
        return 0;
    }

    int LuauBinding::PushInstanceMethods(lua_State* state, uint32_t id) {
        if (_instances == nullptr) {
            return 0;
        }
        int pushed = 0;
        const auto push = [state, id, &pushed](const char* name, lua_CFunction function) {
            lua_pushstring(state, name);
            lua_pushnumber(state, id);
            lua_pushcclosure(state, function, name, 1);
            pushed += 2;
        };
        push("component", &Shell<&LuauBinding::Component>);
        push("find", &Shell<&LuauBinding::Find>);
        push("sceneSystem", &Shell<&LuauBinding::FindSystem>);
        push("on", &Shell<&LuauBinding::On>);
        push("listen", &Shell<&LuauBinding::Listen>);
        push("emit", &Shell<&LuauBinding::Emit>);
        if (_instances->GetNodeHost() != nullptr) {
            push("node", &Shell<&LuauBinding::SelfNode>);
            push("element", &Shell<&LuauBinding::SelfElement>);
            push("spawn", &Shell<&LuauBinding::Spawn>);
            push("clone", &Shell<&LuauBinding::Clone>);
        }
        return pushed;
    }

    int LuauBinding::Component(lua_State* state) {
        const Optional<StringView> type = ToText(state, 2);
        if (!lua_istable(state, 1) || !type) {
            return PushError(state, kRaise, ScriptStatus::bad_arguments, "self:component takes the name of a component type");
        }
        Optional<StringView> script;
        if (!ReadOptionalText(state, 3, script)) {
            return PushError(state, kRaise, ScriptStatus::bad_arguments, kScriptFileNotText);
        }
        return PushComponent(state, std::nullopt, *type, script);
    }

    int LuauBinding::Find(lua_State* state) {
        const Optional<StringView> path = ToText(state, 2);
        const Optional<StringView> type = ToText(state, 3);
        if (!lua_istable(state, 1) || !path || !type) {
            return PushError(state, kRaise, ScriptStatus::bad_arguments, "self:find takes the path of a node and the name of a component type");
        }
        Optional<StringView> script;
        if (!ReadOptionalText(state, 4, script)) {
            return PushError(state, kRaise, ScriptStatus::bad_arguments, kScriptFileNotText);
        }
        return PushComponent(state, path, *type, script);
    }

    int LuauBinding::FindSystem(lua_State* state) {
        const Optional<StringView> name = ToText(state, 2);
        if (!lua_istable(state, 1) || !name) {
            return PushError(state, kRaise, ScriptStatus::bad_arguments, "self:sceneSystem takes the name of the type of a scene system");
        }
        const auto instance = static_cast<uint32_t>(lua_tonumber(state, lua_upvalueindex(1)));
        return PushFoundObject(state, _instances->FindSceneSystem(instance, *name));
    }

    int LuauBinding::On(lua_State* state) {
        const ScriptHandle* object = ToLuauObject(state, 2);
        const int eventSlot = object != nullptr ? 3 : 2;
        const Optional<StringView> event = ToText(state, eventSlot);
        if (!lua_istable(state, 1) || !event || !lua_isfunction(state, eventSlot + 1)) {
            return PushError(state, kRaise, ScriptStatus::bad_arguments, "self:on takes the name of an event, or an object and the name of its event, then a function");
        }
        const auto instance = static_cast<uint32_t>(lua_tonumber(state, lua_upvalueindex(1)));
        LuauRef handler(lua_mainthread(state), lua_ref(state, eventSlot + 1));
        const auto subscribed = _instances->Subscribe(instance, object != nullptr ? Optional<ScriptHandle>(*object) : Optional<ScriptHandle>{}, *event, std::move(handler));
        if (!subscribed) {
            return PushError(state, kRaise, subscribed.error().code, subscribed.error().message);
        }
        return 0;
    }

    int LuauBinding::PushComponent(lua_State* state, Optional<StringView> path, StringView type, Optional<StringView> script) {
        const auto instance = static_cast<uint32_t>(lua_tonumber(state, lua_upvalueindex(1)));
        const auto found = _instances->FindComponent(instance, path, type, script);
        if (!found) {
            return PushError(state, kRaise, found.error().code, found.error().message);
        }
        if (!*found) {
            lua_pushnil(state);
        } else {
            PushObject(state, **found);
        }
        return 1;
    }

    int LuauBinding::VarsGet(lua_State* state) {
        const Optional<StringView> name = ToText(state, 1);
        if (!name || name->empty()) {
            return PushError(state, kRaise, ScriptStatus::bad_arguments, "bagi.vars.get takes the name of a variable and, if wanted, a default");
        }
        const UIVars& variables = CoreManager::GetUIVars();
        // Found, never interned: a read must not grow the pool
        const Optional<PoolString> known = PoolString::Find(*name);
        if (known && variables.Has(*known)) {
            const StringView value = variables.Get(*known);
            lua_pushlstring(state, value.data(), value.size());
        } else if (lua_gettop(state) >= 2) {
            lua_pushvalue(state, 2);
        } else {
            lua_pushnil(state);
        }
        return 1;
    }

    int LuauBinding::VarsSet(lua_State* state) {
        const Optional<StringView> name = ToText(state, 1);
        const int type = lua_type(state, 2);
        if (!name || name->empty() || (type != LUA_TSTRING && type != LUA_TNUMBER && type != LUA_TBOOLEAN && type != LUA_TNIL)) {
            return PushError(state, kRaise, ScriptStatus::bad_arguments, "bagi.vars.set takes the name of a variable and a text, a number, a boolean or nil");
        }
        UIVars& variables = CoreManager::GetUIVars();
        if (type == LUA_TNIL) {
            if (const Optional<PoolString> known = PoolString::Find(*name)) {
                variables.Remove(*known);
            }
            return 0;
        }
        const Optional<StringView> text = ToText(state, 2);
        if (text && text->size() > UITextEdit::kMaxBytes) {
            return PushError(state, kRaise, ScriptStatus::limit_exceeded, Format("a variable holds a text of at most {} bytes", UITextEdit::kMaxBytes));
        }
        // Before the name is interned, so that a refused write leaves nothing
        const size_t limit = _guard.GetLimits().variables;
        if (limit != 0 && variables.GetCount() >= limit) {
            if (const Optional<PoolString> known = PoolString::Find(*name); !known || !variables.Has(*known)) {
                return PushError(state, kRaise, ScriptStatus::limit_exceeded, Format("there are at most {} variables: remove one with nil", limit));
            }
        }
        const Optional<PoolString> variable = InternUnderBudget(*name);
        if (!variable) {
            return PushNameRefused(state, kRaise, "variable");
        }
        if (text) {
            variables.Set(*variable, *text);
        } else if (type == LUA_TBOOLEAN) {
            variables.Set(*variable, lua_toboolean(state, 2) != 0);
        } else {
            variables.Set(*variable, lua_tonumber(state, 2));
        }
        return 0;
    }

    int LuauBinding::ChartsAdd(lua_State* state) {
        const Optional<StringView> name = ToText(state, 1);
        if (!name || name->empty() || lua_type(state, 2) != LUA_TNUMBER || lua_type(state, 3) != LUA_TNUMBER) {
            return PushError(state, kRaise, ScriptStatus::bad_arguments, "bagi.charts.add takes the name of a series and two numbers, x and y");
        }
        const double x = lua_tonumber(state, 2);
        const double y = lua_tonumber(state, 3);
        // Before the name: a refused point must not grow the pool
        const UIChartResult checked = UIChartData::CheckPoint(x, y);
        if (checked == UIChartResult::NotFinite) {
            return PushError(state, kRaise, ScriptStatus::bad_arguments, "bagi.charts.add takes finite numbers only");
        }
        if (checked != UIChartResult::Ok) {
            return PushError(state, kRaise, ScriptStatus::limit_exceeded, Format("a coordinate of a chart is at most {} in magnitude", UIChartData::kMaxMagnitude));
        }
        const Optional<PoolString> series = InternUnderBudget(*name);
        if (!series) {
            return PushNameRefused(state, kRaise, "series");
        }
        if (CoreManager::GetUIChartData().Add(*series, x, y) != UIChartResult::Ok) {
            return PushTooManySeries(state, kRaise);
        }
        return 0;
    }

    int LuauBinding::ChartsLimit(lua_State* state) {
        const Optional<StringView> name = ToText(state, 1);
        const double points = lua_type(state, 2) == LUA_TNUMBER ? lua_tonumber(state, 2) : 0.0;
        if (!name || name->empty() || !std::isfinite(points) || points < 1.0 || points != std::floor(points)) {
            return PushError(state, kRaise, ScriptStatus::bad_arguments, "bagi.charts.limit takes the name of a series and a whole number of points, 1 or more");
        }
        if (points > static_cast<double>(UIChartData::kMaxPoints)) {
            return PushError(state, kRaise, ScriptStatus::limit_exceeded, Format("a series keeps at most {} points", UIChartData::kMaxPoints));
        }
        // A new name is interned as for a point: the limit of a series may come before its first one
        const Optional<PoolString> series = InternUnderBudget(*name);
        if (!series) {
            return PushNameRefused(state, kRaise, "series");
        }
        if (CoreManager::GetUIChartData().SetLimit(*series, static_cast<size_t>(points)) != UIChartResult::Ok) {
            return PushTooManySeries(state, kRaise);
        }
        return 0;
    }

    int LuauBinding::ChartsClear(lua_State* state) {
        if (lua_isnoneornil(state, 1)) {
            CoreManager::GetUIChartData().Clear();
            return 0;
        }
        const Optional<StringView> name = ToText(state, 1);
        if (!name || name->empty()) {
            return PushError(state, kRaise, ScriptStatus::bad_arguments, "bagi.charts.clear takes the name of a series or a grid, or nothing");
        }
        // Found, never interned: a name the pool does not have names nothing
        if (const Optional<PoolString> series = PoolString::Find(*name)) {
            CoreManager::GetUIChartData().Clear(*series);
        }
        return 0;
    }

    int LuauBinding::ChartsGrid(lua_State* state) {
        constexpr int kFirstEnd = 4;
        constexpr int kEnds = 4;
        const Optional<StringView> name = ToText(state, 1);
        const Optional<double> columns = ToWholeNumber(state, 2);
        const Optional<double> rows = ToWholeNumber(state, 3);
        int given = 0;
        double ends[kEnds] = {};
        bool numbers = true;
        for (int i = 0; i < kEnds; ++i) {
            if (lua_isnoneornil(state, kFirstEnd + i)) {
                continue;
            }
            ++given;
            numbers = numbers && lua_type(state, kFirstEnd + i) == LUA_TNUMBER;
            ends[i] = lua_tonumber(state, kFirstEnd + i);
        }
        if (!name || name->empty() || !columns || !rows || *columns < 1.0 || *rows < 1.0 || !numbers || (given != 0 && given != kEnds)) {
            return PushError(state, kRaise, ScriptStatus::bad_arguments,
                             "bagi.charts.grid takes the name of a grid, its columns and rows (whole numbers, 1 or more) and, together or not at all, the numbers x0, x1, y0 and y1");
        }
        const Optional<UIChartArea> area = given == 0 ? Optional<UIChartArea>() : UIChartArea{ends[0], ends[1], ends[2], ends[3]};
        // A side past the bound would not fit the integer it becomes
        const bool sides = *columns <= UIChartData::kMaxGridSide && *rows <= UIChartData::kMaxGridSide;
        // Before the name: a refused grid must not grow the pool
        const UIChartResult checked = sides ? UIChartData::CheckGrid(static_cast<uint32_t>(*columns), static_cast<uint32_t>(*rows), area) : UIChartResult::OutOfRange;
        if (checked == UIChartResult::NotFinite) {
            return PushError(state, kRaise, ScriptStatus::bad_arguments, "bagi.charts.grid takes finite numbers only");
        }
        if (checked == UIChartResult::EmptyArea) {
            return PushError(state, kRaise, ScriptStatus::bad_arguments, "the area of a grid goes from x0 up to a greater x1 and from y0 up to a greater y1");
        }
        if (checked != UIChartResult::Ok) {
            return PushError(state, kRaise, ScriptStatus::limit_exceeded,
                             Format("a grid has at most {} columns or rows and {} cells, and an end of its area is at most {} in magnitude", UIChartData::kMaxGridSide, UIChartData::kMaxGridCells,
                                    UIChartData::kMaxMagnitude));
        }
        const Optional<PoolString> grid = InternUnderBudget(*name);
        if (!grid) {
            return PushNameRefused(state, kRaise, "grid");
        }
        if (CoreManager::GetUIChartData().MakeGrid(*grid, static_cast<uint32_t>(*columns), static_cast<uint32_t>(*rows), area) != UIChartResult::Ok) {
            return PushError(state, kRaise, ScriptStatus::limit_exceeded, Format("there are at most {} chart grids", UIChartData::kMaxGrids));
        }
        return 0;
    }

    int LuauBinding::ChartsCell(lua_State* state) {
        const Optional<StringView> name = ToText(state, 1);
        const Optional<double> column = ToWholeNumber(state, 2);
        const Optional<double> row = ToWholeNumber(state, 3);
        const double value = lua_type(state, 4) == LUA_TNUMBER ? lua_tonumber(state, 4) : 0.0;
        if (!name || name->empty() || !column || !row || lua_type(state, 4) != LUA_TNUMBER || !std::isfinite(value)) {
            return PushError(state, kRaise, ScriptStatus::bad_arguments, "bagi.charts.cell takes the name of a grid, a column and a row (whole numbers from 1) and a finite value");
        }
        if (UIChartData::CheckValue(value) != UIChartResult::Ok) {
            return PushError(state, kRaise, ScriptStatus::limit_exceeded, Format("a value of a grid is at most {} in magnitude", UIChartData::kMaxMagnitude));
        }
        UIChartData& data = CoreManager::GetUIChartData();
        // Found, never interned: a name the pool does not have has no grid
        const Optional<PoolString> grid = PoolString::Find(*name);
        const UIChartGrid shape = grid ? data.ReadGrid(*grid) : UIChartGrid{};
        if (shape.columns == 0) {
            return PushError(state, kRaise, ScriptStatus::not_found, Format("there is no chart grid '{}': bagi.charts.grid makes one", ShownName(*name)));
        }
        if (*column < 1.0 || *column > shape.columns || *row < 1.0 || *row > shape.rows) {
            return PushError(state, kRaise, ScriptStatus::out_of_range, Format("the grid '{}' has {} columns and {} rows, counted from 1", ShownName(*name), shape.columns, shape.rows));
        }
        data.SetCell(*grid, static_cast<uint32_t>(*column) - 1, static_cast<uint32_t>(*row) - 1, value);
        return 0;
    }

    Optional<PoolString> LuauBinding::InternUnderBudget(StringView name) {
        if (const Optional<PoolString> known = PoolString::Find(name)) {
            return known;
        }
        if (name.size() > ReaderLimits::kMaxPoolStringBytes || !_newNames.Take(name)) {
            return std::nullopt;
        }
        return PoolString::Intern(name);
    }

    void LuauBinding::PushObject(lua_State* state, ScriptHandle handle) {
        if (handle.slot >= _generations.size()) {
            _generations.resize(handle.slot + 1, 0);
        }
        // Not keyed by a pointer: it has 32 bits on the web
        const int key = static_cast<int>(handle.slot) + 1;
        lua_getref(state, _objects);
        if (_generations[handle.slot] == handle.generation) {
            lua_rawgeti(state, -1, key);
        } else {
            void* memory = lua_newuserdatatagged(state, sizeof(ScriptHandle), kLuauObjectTag);
            new (memory) ScriptHandle(handle);
            lua_getref(state, _metatable);
            lua_setmetatable(state, -2);
            lua_pushvalue(state, -1);
            lua_rawseti(state, -3, key);
            _generations[handle.slot] = handle.generation;
        }
        lua_remove(state, -2);
    }

    int LuauBinding::Push(lua_State* state, const ScriptValue& value) {
        if (const ScriptHandle* handle = std::get_if<ScriptHandle>(&value)) {
            PushObject(state, *handle);
            return 1;
        }
        if (const NodeId* node = std::get_if<NodeId>(&value)) {
            PushNodeById(state, node->value);
            return 1;
        }
        if (const Optional<LeafRefusal> refusal = PushLuauValue(state, value)) {
            return PushError(state, kRaise, ScriptStatusOf(refusal->code), refusal->reason);
        }
        return 1;
    }

    int LuauBinding::Root(lua_State* state) {
        const Optional<StringView> name = ToText(state, 1);
        if (!name) {
            return PushError(state, kRaise, ScriptStatus::bad_arguments, "bagi.root takes the name of a root");
        }
        const auto handle = _host.Root(*name);
        if (!handle) {
            return PushError(state, kRaise, handle.error().code, handle.error().message);
        }
        PushObject(state, *handle);
        return 1;
    }

    int LuauBinding::Get(lua_State* state) {
        const ScriptHandle* object = ToLuauObject(state, 1);
        const Optional<StringView> path = ToText(state, 2);
        if (object == nullptr || !path) {
            return PushError(state, kRaise, ScriptStatus::bad_arguments, "bagi.get takes an object and a path");
        }
        const auto value = _host.Get(*object, *path);
        if (!value) {
            return PushError(state, kRaise, value.error().code, value.error().message);
        }
        return Push(state, *value);
    }

    int LuauBinding::Set(lua_State* state) {
        const ScriptHandle* object = ToLuauObject(state, 1);
        const Optional<StringView> path = ToText(state, 2);
        if (object == nullptr || !path || lua_gettop(state) < 3) {
            return PushError(state, kRaise, ScriptStatus::bad_arguments, "bagi.set takes an object, a path and a value");
        }
        const auto type = _host.TypeOf(*object);
        if (!type) {
            return PushError(state, kRaise, type.error().code, type.error().message);
        }
        Optional<MathType> math;
        if (lua_istable(state, 3) || lua_isvector(state, 3)) {
            math = _host.MathTypeAt(**type, *path);
        }
        const auto value = ReadLuauWriteValue(state, 3, math);
        if (!value) {
            return PushError(state, kRaise, ScriptStatusOf(value.error().code), Format("path '{}': {}", ShownName(*path), value.error().reason));
        }
        if (const auto written = _host.Set(*object, *path, *value); !written) {
            return PushError(state, kRaise, written.error().code, written.error().message);
        }
        return 0;
    }

    int LuauBinding::Index(lua_State* state) {
        const ScriptHandle* object = ToLuauObject(state, 1);
        if (object == nullptr) {
            return PushError(state, kRaise, ScriptStatus::bad_arguments, "there is no object to index");
        }
        const auto type = _host.TypeOf(*object);
        if (!type) {
            return PushError(state, kRaise, type.error().code, type.error().message);
        }
        TypeMembers& members = MembersOf(state, **type);
        PushMember(state, members);
        if (lua_isfunction(state, -1)) {
            return 1;
        }
        if (lua_type(state, -1) != LUA_TNUMBER) {
            return PushError(state, kRaise, ScriptStatus::not_found, Format("type '{}' has no member '{}'", (*type)->Name(), ShownKey(state, 2)));
        }
        Field& field = members.fields[static_cast<size_t>(lua_tointeger(state, -1)) - 1];
        if (!field.property) {
            // Refused when the host holds its limit of them: the path form serves then
            if (const auto property = _host.ResolveProperty(**type, field.desc->name)) {
                field.property = *property;
            }
        }
        const auto value = field.property ? _host.Get(*object, *field.property) : _host.Get(*object, field.desc->name);
        if (!value) {
            return PushError(state, kRaise, value.error().code, value.error().message);
        }
        return Push(state, *value);
    }

    int LuauBinding::NewIndex(lua_State* state) {
        const ScriptHandle* object = ToLuauObject(state, 1);
        if (object == nullptr) {
            return PushError(state, kRaise, ScriptStatus::bad_arguments, "there is no object to write");
        }
        const auto type = _host.TypeOf(*object);
        if (!type) {
            return PushError(state, kRaise, type.error().code, type.error().message);
        }
        TypeMembers& members = MembersOf(state, **type);
        PushMember(state, members);
        if (lua_isfunction(state, -1)) {
            return PushError(state, kRaise, ScriptStatus::read_only, Format("member '{}' is a method and cannot be written", ShownKey(state, 2)));
        }
        if (lua_type(state, -1) != LUA_TNUMBER) {
            return PushError(state, kRaise, ScriptStatus::not_found, Format("type '{}' has no member '{}'", (*type)->Name(), ShownKey(state, 2)));
        }
        Field& field = members.fields[static_cast<size_t>(lua_tointeger(state, -1)) - 1];
        const auto value = ReadLuauWriteValue(state, 3, MathTypeOf(*field.desc->type));
        if (!value) {
            return PushError(state, kRaise, ScriptStatusOf(value.error().code), Format("path '{}': {}", field.desc->name, value.error().reason));
        }
        if (!field.property) {
            if (const auto property = _host.ResolveProperty(**type, field.desc->name)) {
                field.property = *property;
            }
        }
        const auto written = field.property ? _host.Set(*object, *field.property, *value) : _host.Set(*object, field.desc->name, *value);
        if (!written) {
            return PushError(state, kRaise, written.error().code, written.error().message);
        }
        return 0;
    }

    int LuauBinding::Invoke(lua_State* state) {
        const Optional<StringView> method = ToText(state, lua_upvalueindex(1));
        const ScriptHandle* object = ToLuauObject(state, 1);
        if (object == nullptr) {
            return PushError(state, kRaise, ScriptStatus::bad_arguments, Format("method '{}' is called on its object: object:{}(...)", *method, *method));
        }
        const auto type = _host.TypeOf(*object);
        if (!type) {
            return PushError(state, kRaise, type.error().code, type.error().message);
        }
        const MethodRef found = _host.Registry().FindMethod(**type, *method);
        SmallVector<ScriptValue, kInlineArguments> arguments;
        if (found) {
            const Span<const ParamDesc> params = found.method->params;
            const auto count = static_cast<size_t>(lua_gettop(state) - 1);
            for (size_t i = 0; i < count; ++i) {
                if (i >= params.size()) {
                    // The host counts them and refuses
                    arguments.push_back(ScriptValue{});
                    continue;
                }
                const int slot = static_cast<int>(i) + 2;
                const Optional<MathType> math = MathTypeOf(ValueTypeOf(*params[i].type));
                // A struct or a list, which the host reads out of the table itself
                if (!math && lua_istable(state, slot)) {
                    arguments.push_back(ScriptTable{static_cast<uint32_t>(slot)});
                    continue;
                }
                const auto value = ReadLuauValue(state, slot, math);
                if (!value) {
                    return PushError(state, kRaise, ScriptStatus::bad_arguments, Format("argument '{}': {}", params[i].name, value.error().reason));
                }
                arguments.push_back(*value);
            }
        }
        LuauScriptValues values(state);
        std::expected<ScriptValue, ScriptError> result;
        const auto call = [&](ISerializer* sink) { result = _host.Call(*object, *method, Span<const ScriptValue>(arguments.data(), arguments.size()), &values, sink); };
        bool table = false;
        if (found) {
            const auto pushLink = [this, state](const LuauLink& link) { return PushLink(state, link); };
            table = PushLuauResult(state, *found.method->result, _host.Registry(), pushLink, [&call](ISerializer& sink) { call(&sink); });
        } else {
            // The host says that there is no such method
            call(nullptr);
        }
        if (!result) {
            return PushError(state, kRaise, result.error().code, result.error().message);
        }
        return table ? 1 : Push(state, *result);
    }

    bool LuauBinding::PushLink(lua_State* state, const LuauLink& link) {
        ILuauNodeHost* const nodes = _instances != nullptr ? _instances->GetNodeHost() : nullptr;
        if (nodes == nullptr) {
            return false;
        }
        if (const NodeId* id = std::get_if<NodeId>(&link)) {
            PushNodeById(state, id->value);
            return true;
        }
        // A result with a `const` pointee is refused before the call (`ScriptShapeOf`), so what is written here was not `const`
        if (const auto* node = std::get_if<const SceneNode*>(&link)) {
            const Optional<NodeId> handed = nodes->HandOutNode(const_cast<SceneNode&>(**node));
            if (handed) {
                PushNode(state, handed->value);
            }
            return handed.has_value();
        }
        const Optional<ScriptHandle> handle = nodes->HandOutComponent(const_cast<IComponent&>(*std::get<const IComponent*>(link)));
        if (handle) {
            PushObject(state, *handle);
        }
        return handle.has_value();
    }

    LuauBinding::TypeMembers& LuauBinding::MembersOf(lua_State* state, const TypeInfo& type) {
        if (const auto found = _types.find(&type); found != _types.end()) {
            return *found->second;
        }
        const TypeRegistry& registry = _host.Registry();
        auto members = MakeUnique<TypeMembers>();
        lua_createtable(state, 0, 0);
        for (const TypeInfo* info = &type; info != nullptr; info = info->parentHash != 0 ? registry.Find(info->parentHash) : nullptr) {
            for (const MethodDesc& method : info->methods) {
                lua_pushlstring(state, method.name.data(), method.name.size());
                lua_pushvalue(state, -1);
                lua_pushcclosure(state, &Shell<&LuauBinding::Invoke>, "bagi.method", 1);
                lua_rawset(state, -3);
            }
        }
        // A method of an element that is not reflected: its components are a list, which a script cannot reach into
        if (_instances != nullptr && _instances->GetNodeHost() != nullptr) {
            const TypeInfo* const element = registry.Find(UIElement::GetStaticTypeMeta().typeHash);
            if (element != nullptr && registry.IsDerivedFrom(type, *element)) {
                lua_pushcfunction(state, &Shell<&LuauBinding::ElementComponent>, "element.component");
                lua_setfield(state, -2, "component");
            }
        }
        // After the methods, so a field wins; the ancestors' first, so the nearest declaration wins
        for (const FieldRef& ref : registry.AllFields(type)) {
            members->fields.push_back(Field{ref.field, std::nullopt});
            lua_pushlstring(state, ref.field->name.data(), ref.field->name.size());
            lua_pushinteger(state, static_cast<int>(members->fields.size()));
            lua_rawset(state, -3);
        }
        members->table = lua_ref(state, -1);
        lua_pop(state, 1);
        return *_types.emplace(&type, std::move(members)).first->second;
    }

    void LuauBinding::PushMember(lua_State* state, const TypeMembers& members) {
        lua_getref(state, members.table);
        lua_pushvalue(state, 2);
        lua_rawget(state, -2);
    }

    void LuauBinding::InstallNodes(lua_State* state) {
        lua_createtable(state, 0, 3);
        lua_pushcfunction(state, &Shell<&LuauBinding::NodeIndex>, "bagi.node.__index");
        lua_setfield(state, -2, "__index");
        lua_pushcfunction(state, &Shell<&LuauBinding::NodeNewIndex>, "bagi.node.__newindex");
        lua_setfield(state, -2, "__newindex");
        lua_pushstring(state, kNodeMetaName);
        lua_setfield(state, -2, "__metatable");
        _nodeMetatable = lua_ref(state, -1);
        lua_pop(state, 1);

        lua_createtable(state, 0, 10);
        lua_pushcfunction(state, &Shell<&LuauBinding::NodeParent>, "node.parent");
        lua_setfield(state, -2, "parent");
        lua_pushcfunction(state, &Shell<&LuauBinding::NodeChildren>, "node.children");
        lua_setfield(state, -2, "children");
        lua_pushcfunction(state, &Shell<&LuauBinding::NodeWorldPosition>, "node.worldPosition");
        lua_setfield(state, -2, "worldPosition");
        lua_pushcfunction(state, &Shell<&LuauBinding::NodeElement>, "node.element");
        lua_setfield(state, -2, "element");
        lua_pushcfunction(state, &Shell<&LuauBinding::NodeCall>, "node.call");
        lua_setfield(state, -2, "call");
        lua_pushcfunction(state, &Shell<&LuauBinding::NodeCallScript>, "node.callScript");
        lua_setfield(state, -2, "callScript");
        lua_pushcfunction(state, &Shell<&LuauBinding::NodeComponent>, "node.component");
        lua_setfield(state, -2, "component");
        lua_pushcfunction(state, &Shell<&LuauBinding::NodeChild>, "node.node");
        lua_setfield(state, -2, "node");
        lua_pushcfunction(state, &Shell<&LuauBinding::NodeRemove>, "node.remove");
        lua_setfield(state, -2, "remove");
        lua_pushcfunction(state, &Shell<&LuauBinding::NodeExists>, "node.exists");
        lua_setfield(state, -2, "exists");
        _nodeMembers = lua_ref(state, -1);
        lua_pop(state, 1);

        // Weak values, and it may shrink: what no script holds any more leaves it
        lua_createtable(state, 0, 0);
        lua_createtable(state, 0, 1);
        lua_pushstring(state, "vs");
        lua_setfield(state, -2, "__mode");
        lua_setmetatable(state, -2);
        _nodeValues = lua_ref(state, -1);
        lua_pop(state, 1);
    }

    void LuauBinding::PushNode(lua_State* state, uint64_t node) {
        // A number is exact far past the nodes a process can make
        const auto key = static_cast<double>(node);
        lua_getref(state, _nodeValues);
        lua_pushnumber(state, key);
        lua_rawget(state, -2);
        if (lua_isnil(state, -1)) {
            lua_pop(state, 1);
            void* memory = lua_newuserdatatagged(state, sizeof(uint64_t), kLuauNodeTag);
            new (memory) uint64_t(node);
            lua_getref(state, _nodeMetatable);
            lua_setmetatable(state, -2);
            lua_pushnumber(state, key);
            lua_pushvalue(state, -2);
            lua_rawset(state, -4);
        }
        lua_remove(state, -2);
    }

    void LuauBinding::PushNodeById(lua_State* state, uint64_t node) {
        ILuauNodeHost* const nodes = _instances != nullptr ? _instances->GetNodeHost() : nullptr;
        if (nodes == nullptr) {
            lua_pushnil(state);
            return;
        }
        nodes->HandOutById(node);
        PushNode(state, node);
    }

    int LuauBinding::PushFoundNode(lua_State* state, const std::expected<Optional<uint64_t>, ScriptError>& found) {
        if (!found) {
            return PushError(state, kRaise, found.error().code, found.error().message);
        }
        if (!*found) {
            lua_pushnil(state);
        } else {
            PushNode(state, **found);
        }
        return 1;
    }

    int LuauBinding::SelfNode(lua_State* state) {
        Optional<StringView> path;
        if (lua_gettop(state) >= 2 && !lua_isnil(state, 2)) {
            path = ToText(state, 2);
            if (!path) {
                return PushError(state, kRaise, ScriptStatus::bad_arguments, "self:node takes the path of a node or nothing");
            }
        }
        if (!lua_istable(state, 1)) {
            return PushError(state, kRaise, ScriptStatus::bad_arguments, "self:node is called on the instance: self:node(path)");
        }
        const auto instance = static_cast<uint32_t>(lua_tonumber(state, lua_upvalueindex(1)));
        return PushFoundNode(state, _instances->GetNodeHost()->FindNode(instance, path));
    }

    int LuauBinding::PushNewNode(lua_State* state, const std::expected<uint64_t, ScriptError>& made) {
        if (!made) {
            return PushError(state, kRaise, made.error().code, made.error().message);
        }
        PushNode(state, *made);
        return 1;
    }

    int LuauBinding::Spawn(lua_State* state) {
        const Optional<StringView> file = ToText(state, 2);
        const Optional<ScriptNodeRef> parent = ToNodeRef(state, 3);
        Optional<StringView> name;
        if (!lua_istable(state, 1) || !file || !parent || !ReadOptionalText(state, 4, name)) {
            return PushError(state, kRaise, ScriptStatus::bad_arguments, "self:spawn takes a node file, a parent (a node or its path) and an optional name");
        }
        const auto instance = static_cast<uint32_t>(lua_tonumber(state, lua_upvalueindex(1)));
        return PushNewNode(state, _instances->GetNodeHost()->SpawnNode(instance, *file, *parent, name));
    }

    int LuauBinding::Clone(lua_State* state) {
        const Optional<ScriptNodeRef> source = ToNodeRef(state, 2);
        const Optional<ScriptNodeRef> parent = ToNodeRef(state, 3);
        Optional<StringView> name;
        if (!lua_istable(state, 1) || !source || !parent || !ReadOptionalText(state, 4, name)) {
            return PushError(state, kRaise, ScriptStatus::bad_arguments, "self:clone takes a node or its path, a parent (a node or its path) and an optional name");
        }
        const auto instance = static_cast<uint32_t>(lua_tonumber(state, lua_upvalueindex(1)));
        return PushNewNode(state, _instances->GetNodeHost()->CloneNode(instance, *source, *parent, name));
    }

    int LuauBinding::NodeIndex(lua_State* state) {
        const uint64_t* id = ToNode(state, 1);
        if (id == nullptr) {
            return PushError(state, kRaise, ScriptStatus::bad_arguments, "there is no node to index");
        }
        const Optional<StringView> key = ToText(state, 2);
        const SceneNode* const node = _instances->GetNodeHost()->ResolveNode(*id);
        lua_getref(state, _nodeMembers);
        lua_pushvalue(state, 2);
        lua_rawget(state, -2);
        const bool method = lua_isfunction(state, -1);
        // Removing has one meaning and `exists` never errs, so both answer for a node that is gone; the calls refuse it themselves, with a message that
        // names the method and the scripts
        if (node == nullptr && !(method && (key == StringView("exists") || key == StringView("remove") || key == StringView("call") || key == StringView("callScript")))) {
            return PushStaleNode(state, kRaise);
        }
        if (method) {
            return 1;
        }
        if (key == StringView("name")) {
            const StringView name = node->GetName().ToStringView();
            lua_pushlstring(state, name.data(), name.size());
        } else if (key == StringView("layer")) {
            lua_pushinteger(state, node->GetLayer());
        } else if (key == StringView("visible")) {
            lua_pushboolean(state, node->IsVisible());
        } else {
            return PushError(state, kRaise, ScriptStatus::not_found, Format("a node has no member '{}'", ShownKey(state, 2)));
        }
        return 1;
    }

    int LuauBinding::NodeNewIndex(lua_State* state) {
        const uint64_t* id = ToNode(state, 1);
        if (id == nullptr) {
            return PushError(state, kRaise, ScriptStatus::bad_arguments, "there is no node to write");
        }
        SceneNode* const node = _instances->GetNodeHost()->ResolveNode(*id);
        if (node == nullptr) {
            return PushStaleNode(state, kRaise);
        }
        const Optional<StringView> key = ToText(state, 2);
        if (key == StringView("layer")) {
            if (lua_type(state, 3) != LUA_TNUMBER) {
                return PushError(state, kRaise, ScriptStatus::type_mismatch, "the layer of a node is a whole number");
            }
            const double layer = lua_tonumber(state, 3);
            constexpr double kLowest = std::numeric_limits<int32_t>::min();
            constexpr double kHighest = std::numeric_limits<int32_t>::max();
            // Written so that a NaN is refused too
            if (!(layer >= kLowest && layer <= kHighest) || layer != static_cast<double>(static_cast<int32_t>(layer))) {
                return PushError(state, kRaise, ScriptStatus::out_of_range, "the layer of a node is a whole number of 32 bits");
            }
            node->SetLayer(static_cast<int32_t>(layer));
        } else if (key == StringView("visible")) {
            if (lua_type(state, 3) != LUA_TBOOLEAN) {
                return PushError(state, kRaise, ScriptStatus::type_mismatch, "the visibility of a node is a boolean");
            }
            node->SetVisible(lua_toboolean(state, 3) != 0);
        } else {
            lua_getref(state, _nodeMembers);
            lua_pushvalue(state, 2);
            lua_rawget(state, -2);
            if (key == StringView("name") || lua_isfunction(state, -1)) {
                return PushError(state, kRaise, ScriptStatus::read_only, Format("member '{}' of a node cannot be written", ShownKey(state, 2)));
            }
            return PushError(state, kRaise, ScriptStatus::not_found, Format("a node has no member '{}'", ShownKey(state, 2)));
        }
        return 0;
    }

    int LuauBinding::NodeComponent(lua_State* state) {
        const uint64_t* id = ToNode(state, 1);
        const Optional<StringView> type = ToText(state, 2);
        if (id == nullptr || !type) {
            return PushError(state, kRaise, ScriptStatus::bad_arguments, "node:component takes the name of a component type");
        }
        Optional<StringView> script;
        if (!ReadOptionalText(state, 3, script)) {
            return PushError(state, kRaise, ScriptStatus::bad_arguments, kScriptFileNotText);
        }
        ILuauNodeHost& nodes = *_instances->GetNodeHost();
        SceneNode* const node = nodes.ResolveNode(*id);
        if (node == nullptr) {
            return PushStaleNode(state, kRaise);
        }
        const auto found = nodes.ComponentOf(*node, *type, script);
        if (!found) {
            return PushError(state, kRaise, found.error().code, found.error().message);
        }
        if (!*found) {
            lua_pushnil(state);
        } else {
            PushObject(state, **found);
        }
        return 1;
    }

    int LuauBinding::NodeElement(lua_State* state) {
        const uint64_t* id = ToNode(state, 1);
        const Optional<StringView> name = ToText(state, 2);
        if (id == nullptr || !name) {
            return PushError(state, kRaise, ScriptStatus::bad_arguments, "node:element takes the name of a UI element of the canvas of the node");
        }
        ILuauNodeHost& nodes = *_instances->GetNodeHost();
        SceneNode* const node = nodes.ResolveNode(*id);
        if (node == nullptr) {
            return PushStaleNode(state, kRaise);
        }
        return PushFoundObject(state, nodes.ElementOf(*node, *name));
    }

    int LuauBinding::NodeChild(lua_State* state) {
        const uint64_t* id = ToNode(state, 1);
        const Optional<StringView> path = ToText(state, 2);
        if (id == nullptr || !path) {
            return PushError(state, kRaise, ScriptStatus::bad_arguments, "node:node takes the path of a node below it");
        }
        ILuauNodeHost& nodes = *_instances->GetNodeHost();
        SceneNode* const node = nodes.ResolveNode(*id);
        if (node == nullptr) {
            return PushStaleNode(state, kRaise);
        }
        return PushFoundNode(state, nodes.FindBelow(*node, *path));
    }

    int LuauBinding::NodeParent(lua_State* state) {
        const uint64_t* id = ToNode(state, 1);
        if (id == nullptr) {
            return PushError(state, kRaise, ScriptStatus::bad_arguments, "node:parent is called on a node: node:parent()");
        }
        ILuauNodeHost& nodes = *_instances->GetNodeHost();
        SceneNode* const node = nodes.ResolveNode(*id);
        if (node == nullptr) {
            return PushStaleNode(state, kRaise);
        }
        if (SceneNode* const parent = node->GetParent()) {
            PushNode(state, nodes.HandOut(*parent));
        } else {
            lua_pushnil(state);
        }
        return 1;
    }

    int LuauBinding::NodeChildren(lua_State* state) {
        const uint64_t* id = ToNode(state, 1);
        if (id == nullptr) {
            return PushError(state, kRaise, ScriptStatus::bad_arguments, "node:children is called on a node: node:children()");
        }
        ILuauNodeHost& nodes = *_instances->GetNodeHost();
        SceneNode* const node = nodes.ResolveNode(*id);
        if (node == nullptr) {
            return PushStaleNode(state, kRaise);
        }
        lua_createtable(state, static_cast<int>(node->GetChildren().size()), 0);
        int place = 0;
        for (const auto& child : node->GetChildren()) {
            if (!child->IsPendingRemoval()) {
                PushNode(state, nodes.HandOut(*child));
                lua_rawseti(state, -2, ++place);
            }
        }
        return 1;
    }

    int LuauBinding::NodeWorldPosition(lua_State* state) {
        const uint64_t* id = ToNode(state, 1);
        const float* const given = lua_tovector(state, 2);
        if (id == nullptr || (given == nullptr && !lua_isnoneornil(state, 2))) {
            return PushError(state, kRaise, ScriptStatus::bad_arguments, "node:worldPosition takes a point of the node's box, a vector, or nothing");
        }
        SceneNode* const node = _instances->GetNodeHost()->ResolveNode(*id);
        if (node == nullptr) {
            return PushStaleNode(state, kRaise);
        }
        const IntrusivePtr<TransformComponent> transform = node->GetComponent<TransformComponent>();
        if (!transform) {
            lua_pushnil(state);
            return 1;
        }
        const Vec3 point = given != nullptr ? Vec3{given[0], given[1], given[2]} : Vec3{};
        const Vec3 place = transform->GetWorldMatrix().TransformPoint(point);
        lua_pushvector(state, place.x, place.y, place.z);
        return 1;
    }

    int LuauBinding::NodeRemove(lua_State* state) {
        const uint64_t* id = ToNode(state, 1);
        if (id == nullptr) {
            return PushError(state, kRaise, ScriptStatus::bad_arguments, "node:remove is called on a node: node:remove()");
        }
        if (const auto removed = _instances->GetNodeHost()->RemoveNode(*id); !removed) {
            return PushError(state, kRaise, removed.error().code, removed.error().message);
        }
        return 0;
    }

    int LuauBinding::NodeExists(lua_State* state) {
        const uint64_t* id = ToNode(state, 1);
        if (id == nullptr) {
            return PushError(state, kRaise, ScriptStatus::bad_arguments, "node:exists is called on a node: node:exists()");
        }
        lua_pushboolean(state, _instances->GetNodeHost()->ResolveNode(*id) != nullptr);
        return 1;
    }

}  // namespace BECore
