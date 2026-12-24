#pragma once

#include <BECore/Reflection/TypeInfo.h>
#include <BECore/Reflection/TypeRegistry.h>
#include <BECore/Utils/FunctionRef.h>

struct lua_State;

namespace BECore {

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

}  // namespace BECore
