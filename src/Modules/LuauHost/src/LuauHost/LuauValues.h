#pragma once

#include <BECore/Reflection/LeafConvert.h>
#include <BECore/Scripting/ScriptValue.h>
#include <BECore/Types/Types.h>
#include <expected>

struct lua_State;

namespace BECore {

    /// The userdata tag of an object value, which holds its `ScriptHandle`
    inline constexpr int kLuauObjectTag = 1;
    /// Of a node value, which holds the SceneNode::GetRuntimeId() of its node
    inline constexpr int kLuauNodeTag = 2;

    /**
     * @brief The value in the stack slot @p index as a script host takes it
     *
     * @p target is the math value that is wanted there, if one is: a `vector` and a table do not tell which. A text views the VM's
     * own, so it lives as long as the slot holds it. Raises no Lua error.
     */
    [[nodiscard]] std::expected<ScriptValue, LeafRefusal> ReadLuauValue(lua_State* state, int index, Optional<MathType> target);

    /// The value a write of a field or a path takes: as ReadLuauValue(), but a table where no math value is wanted is a UI colour, one with `token` or with the four channels
    [[nodiscard]] std::expected<ScriptValue, LeafRefusal> ReadLuauWriteValue(lua_State* state, int index, Optional<MathType> target);

    /// Pushes @p value, which is no handle, node or table. A number that a script cannot hold exactly is refused and nothing is pushed
    [[nodiscard]] Optional<LeafRefusal> PushLuauValue(lua_State* state, const ScriptValue& value);

    /// The handle of the object value in the slot @p index, or null when it holds none
    [[nodiscard]] const ScriptHandle* ToLuauObject(lua_State* state, int index);

}  // namespace BECore
