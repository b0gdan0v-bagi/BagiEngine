// The members of LuauBinding behind the node values: making one, `self:node`, `self:spawn`, `self:clone` and what a node is asked
#include <BECore/Scene/Components/TransformComponent.h>
#include <LuauHost/LuauBinding.h>
#include <LuauHost/LuauCall.h>
#include <LuauHost/LuauValues.h>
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

        int PushStaleNode(lua_State* state, int raise) {
            return PushError(state, raise, ScriptStatus::stale_handle, "the node has been removed; only `exists` may be asked of it");
        }

    }  // namespace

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
