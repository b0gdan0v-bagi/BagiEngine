#pragma once

#include <BECore/Reflection/LeafConvert.h>
#include <BECore/Scripting/IScriptValues.h>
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
     * own, so it lives as long as the slot holds it. A table where no math value is wanted is refused: `LuauScriptValues` reads
     * one as a struct or a list. Raises no Lua error.
     */
    [[nodiscard]] std::expected<ScriptValue, LeafRefusal> ReadLuauValue(lua_State* state, int index, Optional<MathType> target);

    /// The value a write of a field or a path takes: as ReadLuauValue(), but a table where no math value is wanted is a UI colour, one with `token` or with the four channels
    [[nodiscard]] std::expected<ScriptValue, LeafRefusal> ReadLuauWriteValue(lua_State* state, int index, Optional<MathType> target);

    /**
     * @brief The tables of one `IScriptHost::Call` as the host reads them: a `ScriptTable` is the stack slot of a table
     *
     * Tables are read raw, so that no metamethod runs while the host reads. What `Field` and `Element` give stays on the stack
     * until `Release`, so the slots below the first `Mark` are not to be moved while a host reads. Raises no Lua error.
     */
    class LuauScriptValues final : public IScriptValues {
    public:
        explicit LuauScriptValues(lua_State* state) : _state(state) {}

        std::expected<ScriptValue, ScriptError> Field(ScriptTable table, StringView name, Optional<MathType> math) override;
        std::expected<size_t, ScriptError> Size(ScriptTable table) override;
        std::expected<ScriptValue, ScriptError> Element(ScriptTable table, size_t index, Optional<MathType> math) override;
        std::expected<void, ScriptError> Keys(ScriptTable table, FunctionRef<bool(StringView)> visitor) override;
        size_t Mark() override;
        void Release(size_t mark) override;

    private:
        /// The value on top as the host takes it; it stays there when the value views it, else it is popped
        std::expected<ScriptValue, ScriptError> Take(Optional<MathType> math);

        lua_State* _state;
    };

    /// Pushes @p value, which is no handle, node or table. A number that a script cannot hold exactly is refused and nothing is pushed
    [[nodiscard]] Optional<LeafRefusal> PushLuauValue(lua_State* state, const ScriptValue& value);

    /// The handle of the object value in the slot @p index, or null when it holds none
    [[nodiscard]] const ScriptHandle* ToLuauObject(lua_State* state, int index);

}  // namespace BECore
