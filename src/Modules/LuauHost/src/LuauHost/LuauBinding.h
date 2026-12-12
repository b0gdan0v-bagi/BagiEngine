#pragma once

#include <BECore/Reflection/TypeInfo.h>
#include <BECore/Scripting/IScriptHost.h>
#include <BECore/Types/Types.h>
#include <cstdint>

struct lua_State;

namespace BECore {

    /**
     * @brief The global `bagi` and the object values of one Lua state, over a script host
     *
     * Every Lua function of it is `Shell` around a member that returns the number of its results, or `kRaise` with the message
     * pushed. The VM is built with `LUA_USE_LONGJMP`, so `lua_error` jumps over destructors: only the shell, which holds nothing,
     * raises.
     */
    class LuauBinding {
    public:
        explicit LuauBinding(IScriptHost& host) : _host(host) {}

        LuauBinding(const LuauBinding&) = delete;
        LuauBinding& operator=(const LuauBinding&) = delete;

        void Install(lua_State* state);

        /// Pushes the object value of @p handle, one and the same for one handle
        void PushObject(lua_State* state, ScriptHandle handle);

        [[nodiscard]] IScriptHost& Host() {
            return _host;
        }

        /// The thread that is in a function of the binding now, a coroutine's own; null when none is
        [[nodiscard]] lua_State* Running() const {
            return _running;
        }

    private:
        struct Field {
            const FieldDesc* desc = nullptr;
            /// Resolved at the first access, so that the host keeps no field that no script touches
            Optional<ScriptPropertyId> property;
        };

        /// The members of one type as scripts index them
        struct TypeMembers {
            /// The reference of a table: a field's name is its place in `fields` (from 1), a method's name is its function
            int table = 0;
            Vector<Field> fields;
        };

        static constexpr int kRaise = -1;

        template <int (LuauBinding::*TImpl)(lua_State*)>
        static int Shell(lua_State* state);

        int Root(lua_State* state);
        int Get(lua_State* state);
        int Set(lua_State* state);
        int Index(lua_State* state);
        int NewIndex(lua_State* state);
        /// A method of an object: the name is the upvalue of the function, so it is looked up in the type the object has now
        int Invoke(lua_State* state);

        /// The result of a function that returns @p value
        int Push(lua_State* state, const ScriptValue& value);
        TypeMembers& MembersOf(lua_State* state, const TypeInfo& type);
        /// Pushes the members table of the type of the object and the entry of the key in the slot 2
        void PushMember(lua_State* state, const TypeMembers& members);

        IScriptHost& _host;
        lua_State* _running = nullptr;
        HashMap<const TypeInfo*, UniquePtr<TypeMembers>> _types;
        /// Per handle slot, the generation of the object value the cache table holds; 0 for none
        Vector<uint32_t> _generations;
        int _objects = 0;
        int _metatable = 0;
    };

}  // namespace BECore
