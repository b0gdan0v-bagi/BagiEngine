#include "LuauBinding.h"

#include <BECore/Reflection/MethodCall.h>
#include <BECore/Reflection/PropertyPath.h>
#include <BECore/Reflection/TypeRegistry.h>
#include <BECore/UI/UIElement.h>
#include <LuauHost/LuauCall.h>
#include <LuauHost/LuauLimits.h>
#include <LuauHost/LuauValues.h>
#include <LuauHost/LuauVm.h>
#include <LuauHost/ScriptNodes.h>
#include <lua.h>
#include <lualib.h>
#include <new>

namespace BECore {

    namespace {

        using LuauCall::kScriptFileNotText;
        using LuauCall::PushError;
        using LuauCall::ReadOptionalText;
        using LuauCall::ShownKey;
        using LuauCall::ToText;

        /// Arguments of a method call that need no heap
        constexpr size_t kInlineArguments = 8;

        constexpr const char* kObjectMetaName = "bagi.object";
        constexpr const char* kNodeMetaName = "bagi.node";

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

        lua_createtable(state, 0, 2);
        lua_pushcfunction(state, &Shell<&LuauBinding::SheetGet>, "bagi.sheet.get");
        lua_setfield(state, -2, "get");
        lua_pushcfunction(state, &Shell<&LuauBinding::SheetCheck>, "bagi.sheet.check");
        lua_setfield(state, -2, "check");
        lua_setreadonly(state, -1, true);
        lua_setfield(state, -2, "sheet");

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

}  // namespace BECore
