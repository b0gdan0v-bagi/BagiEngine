#pragma once

#include <BECore/Reflection/ISerializer.h>
#include <BECore/Reflection/NodeId.h>
#include <BECore/Reflection/TypeInfo.h>
#include <BECore/Reflection/TypeRegistry.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>

struct lua_State;

namespace BECore {

    class IComponent;
    class SceneNode;

    /// What a link in a method result names
    using LuauLink = Variant<NodeId, const SceneNode*, const IComponent*>;

    /**
     * @brief Pushes the table of the reflected fields of @p object, of @p type, as its `Serialize` writes them
     *
     * Values are those of CLAUDE.md, "Values": an enum is its name, a `Vec2`, `Vec3` or `IVec2` a `vector` (a table inside a
     * variant), every other math value, a double vector too, a table, an object a table, a list a table from 1, a map a list of
     * entries with `key`. Call it where a memory error of the VM may be raised over it; it raises nothing else.
     *
     * A `NodeId` is what @p pushNode leaves on the stack for its number, and no entry for none.
     */
    void PushLuauTable(lua_State* state, const TypeInfo& type, const void* object, const TypeRegistry& registry, FunctionRef<void(uint64_t)> pushNode);

    /**
     * @brief Calls @p write with the serializer that a struct or list result of the type @p type is written to under `result`
     *
     * True when something was written, whose table is then on top of the stack. Values are those of PushLuauTable(); a link and a
     * `NodeId` are what @p pushLink leaves on the stack, and left out when it answers false, with a list kept without holes. It
     * raises nothing but a memory error of the VM.
     */
    [[nodiscard]] bool PushLuauResult(lua_State* state, const TypeDesc& type, const TypeRegistry& registry, FunctionRef<bool(const LuauLink&)> pushLink, FunctionRef<void(ISerializer&)> write);

}  // namespace BECore
