// The methods by which a script reaches the UI elements of a canvas by name, and their components

#include <LuauHost/LuauBinding.h>
#include <LuauHost/LuauCall.h>
#include <LuauHost/LuauValues.h>
#include <LuauHost/LuauVm.h>
#include <LuauHost/ScriptNodes.h>
#include <lua.h>
#include <lualib.h>

namespace BECore {

    namespace {

        using LuauCall::PushError;
        using LuauCall::ToText;

    }  // namespace

    int LuauBinding::SelfElement(lua_State* state) {
        const Optional<StringView> name = ToText(state, 2);
        if (!lua_istable(state, 1) || !name) {
            return PushError(state, kRaise, ScriptStatus::bad_arguments, "self:element takes the name of a UI element of the canvas of its node");
        }
        const auto instance = static_cast<uint32_t>(lua_tonumber(state, lua_upvalueindex(1)));
        ILuauNodeHost& nodes = *_instances->GetNodeHost();
        const auto own = nodes.FindNode(instance, std::nullopt);
        if (!own) {
            return PushError(state, kRaise, own.error().code, own.error().message);
        }
        // Nothing for a node that is being removed, as `self:component` answers
        SceneNode* const node = *own ? nodes.ResolveNode(**own) : nullptr;
        if (node == nullptr) {
            lua_pushnil(state);
            return 1;
        }
        return PushFoundObject(state, nodes.ElementOf(*node, *name));
    }

    int LuauBinding::ElementComponent(lua_State* state) {
        const ScriptHandle* element = ToLuauObject(state, 1);
        const Optional<StringView> type = ToText(state, 2);
        if (element == nullptr || !type) {
            return PushError(state, kRaise, ScriptStatus::bad_arguments, "element:component takes the name of a component type");
        }
        return PushFoundObject(state, _instances->GetNodeHost()->ElementComponent(*element, *type));
    }

    int LuauBinding::PushFoundObject(lua_State* state, const std::expected<Optional<ScriptHandle>, ScriptError>& found) {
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

}  // namespace BECore
