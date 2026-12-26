#pragma once

#include <BECore/Reflection/MathTypes.h>
#include <BECore/Scripting/ScriptValue.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <cstddef>
#include <expected>

namespace BECore {

    /**
     * @brief The structs and lists of one call, as a binding holds them: what a `ScriptTable` names
     *
     * The host asks by field name and by position, only inside `IScriptHost::Call` and before the method runs. A value that `Field` or
     * `Element` gives (a text, a table) lives until a `Release` of a `Mark` taken before it. The host releases as it leaves each value,
     * so a binding holds at most one element of a list per level, however long the list is. A refusal is the binding's: its message is
     * what the refused call says.
     */
    class IScriptValues {
    public:
        /// The field @p name of @p table, `monostate` for none. @p math is the math value the field takes, so that the binding knows what to make of its own value
        [[nodiscard]] virtual std::expected<ScriptValue, ScriptError> Field(ScriptTable table, StringView name, Optional<MathType> math) = 0;

        /// The length of @p table as a list; refused when it is none (a key that is no position, a hole)
        [[nodiscard]] virtual std::expected<size_t, ScriptError> Size(ScriptTable table) = 0;

        /// The element @p index, from 0, of the list @p table; @p math as of `Field`
        [[nodiscard]] virtual std::expected<ScriptValue, ScriptError> Element(ScriptTable table, size_t index, Optional<MathType> math) = 0;

        /// Calls @p visitor with each key of @p table until it answers false; refused for a key that is no text
        [[nodiscard]] virtual std::expected<void, ScriptError> Keys(ScriptTable table, FunctionRef<bool(StringView)> visitor) = 0;

        /// Where the values made from now on begin
        [[nodiscard]] virtual size_t Mark() = 0;

        /// Drops the values made since @p mark
        virtual void Release(size_t mark) = 0;

    protected:
        IScriptValues() = default;
        ~IScriptValues() = default;
        IScriptValues(const IScriptValues&) = default;
        IScriptValues& operator=(const IScriptValues&) = default;
        IScriptValues(IScriptValues&&) = default;
        IScriptValues& operator=(IScriptValues&&) = default;
    };

}  // namespace BECore
