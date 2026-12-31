#pragma once

#include <BECore/Reflection/PropertyAccess.h>
#include <BECore/Reflection/TypeInfo.h>
#include <BECore/Scripting/ScriptHost.h>
#include <BECore/Types/Types.h>
#include <LuauHost/LuauTableWriter.h>
#include <cstdint>
#include <expected>

struct lua_State;

namespace BECore {

    class ILuauInstanceHost;
    class LuauGuard;

    /**
     * @brief The globals `bagi` and `input` and the object values of one Lua state; `bagi` is over a script host, `bagi.store` over
     * `CoreManager::GetScriptStore()`, `input` over `CoreManager::GetInputMap()` and
     * `CoreManager::GetCursorCapture()`
     *
     * Every Lua function of it is `Shell` around a member that returns the number of its results, or `kRaise` with the message
     * pushed. The VM is built with `LUA_USE_LONGJMP`, so `lua_error` jumps over destructors: only the shell, which holds nothing,
     * raises.
     *
     * The table `bagi.vars` is over `CoreManager::GetUIVars()`, `bagi.audio` over `CoreManager::GetAudio()`, `bagi.theme` over
     * `CoreManager::GetUIThemes()`, `bagi.quality` over `CoreManager::GetRenderQuality()`, `bagi.charts` over `CoreManager::GetUIChartData()`, `bagi.sheet` over `CoreManager::GetSheets()`.
     *
     * The table `bagi.turn` makes quaternions from degrees and reaches nothing of the engine.
     */
    class LuauBinding {
    public:
        LuauBinding(ScriptHost& host, ILuauInstanceHost* instances, LuauGuard& guard) : _host(host), _instances(instances), _guard(guard) {}

        LuauBinding(const LuauBinding&) = delete;
        LuauBinding& operator=(const LuauBinding&) = delete;

        void Install(lua_State* state);

        /// Pushes a name and a function for every built-in method of the instance @p id; returns how many values it pushed, 0 with no instance host
        int PushInstanceMethods(lua_State* state, uint32_t id);

        /// Pushes the object value of @p handle, one and the same for one handle
        void PushObject(lua_State* state, ScriptHandle handle);

        /// Pushes the node value of @p node, one and the same for one node as long as a script holds it
        void PushNode(lua_State* state, uint64_t node);

        /// PushNode() of a node that engine data names by its id, an event or a method result; `nil` with no node host
        void PushNodeById(lua_State* state, uint64_t node);

        [[nodiscard]] ScriptHost& Host() {
            return _host;
        }

        /// The budgets of the state, which every plain function of it reaches through the binding
        [[nodiscard]] LuauGuard& Guard() {
            return _guard;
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

        /// `bagi.store.get(name, default)`
        int StoreGet(lua_State* state);
        /// `bagi.store.set(name, value)`
        int StoreSet(lua_State* state);
        /// `bagi.store.clear()`
        int StoreClear(lua_State* state);

        /// `input:down(action)`
        int InputDown(lua_State* state);
        /// `input:axis(name)`
        int InputAxis(lua_State* state);
        /// `input:captureCursor()`
        int InputCaptureCursor(lua_State* state);
        /// `input:releaseCursor()`
        int InputReleaseCursor(lua_State* state);

        /// `self:component(type, script)`: the number of the instance is the upvalue
        int Component(lua_State* state);
        /// `self:find(path, type, script)`
        int Find(lua_State* state);
        /// `self:sceneSystem(name)`
        int FindSystem(lua_State* state);
        /// `self:on(event, handler)` and `self:on(object, event, handler)`
        int On(lua_State* state);
        /// `self:listen(name, handler)`
        int Listen(lua_State* state);
        /// `self:emit(name, ...)`
        int Emit(lua_State* state);
        /// Pushes what the instance host answers, `nil` for none
        int PushComponent(lua_State* state, Optional<StringView> path, StringView type, Optional<StringView> script);

        /// `bagi.vars.get(name, default)`
        int VarsGet(lua_State* state);
        /// `bagi.vars.set(name, value)`
        int VarsSet(lua_State* state);
        /// `bagi.sheet.get(path)`
        int SheetGet(lua_State* state);
        /// `bagi.sheet.check(path)`
        int SheetCheck(lua_State* state);
        /// `bagi.audio.volume(bus)`
        int AudioVolume(lua_State* state);
        /// `bagi.audio.setVolume(bus, level)`
        int AudioSetVolume(lua_State* state);
        /// `bagi.audio.muted(bus)`
        int AudioMuted(lua_State* state);
        /// `bagi.audio.setMuted(bus, muted)`
        int AudioSetMuted(lua_State* state);
        /// `bagi.theme.get()`
        int ThemeGet(lua_State* state);
        /// `bagi.theme.set(name)`
        int ThemeSet(lua_State* state);
        /// `bagi.quality.get()`
        int QualityGet(lua_State* state);
        /// `bagi.quality.set(name)`
        int QualitySet(lua_State* state);
        /// `bagi.takeBack()`
        int TakeBack(lua_State* state);
        /// `bagi.turn.of(numberOrVector)`
        int TurnOf(lua_State* state);
        /// `bagi.turn.about(axis, degrees)`
        int TurnAbout(lua_State* state);
        /// `bagi.turn.mul(a, b)`
        int TurnMul(lua_State* state);
        /// `bagi.charts.add(name, x, y)`
        int ChartsAdd(lua_State* state);
        /// `bagi.charts.limit(name, n)`
        int ChartsLimit(lua_State* state);
        /// `bagi.charts.clear(name)`
        int ChartsClear(lua_State* state);
        /// `bagi.charts.grid(name, columns, rows, x0, x1, y0, y1)`
        int ChartsGrid(lua_State* state);
        /// `bagi.charts.cell(name, column, row, value)`
        int ChartsCell(lua_State* state);
        /// The pooled @p name, interned under the budget when the pool has none; empty when it is too long or the budget is spent
        Optional<PoolString> InternUnderBudget(StringView name);
        /// The metatable, the members and the weak cache of the node values
        void InstallNodes(lua_State* state);
        /// `self:node(path)`
        int SelfNode(lua_State* state);
        /// `self:spawn(file, parent, name)`
        int Spawn(lua_State* state);
        /// `self:clone(source, parent, name)`
        int Clone(lua_State* state);
        /// The node a new one came to, or the error of @p made raised
        int PushNewNode(lua_State* state, const std::expected<uint64_t, ScriptError>& made);
        int NodeIndex(lua_State* state);
        int NodeNewIndex(lua_State* state);
        /// `node:component(type, script)`
        int NodeComponent(lua_State* state);
        /// `node:node(path)`
        int NodeChild(lua_State* state);
        /// `node:call(method, ...)`
        int NodeCall(lua_State* state);
        /// `node:callScript(script, method, ...)`
        int NodeCallScript(lua_State* state);
        /// What the two share; the values from the slot @p firstSent on are the arguments of the method
        int CallOnNode(lua_State* state, uint64_t node, Optional<StringView> script, StringView method, int firstSent);
        /// `node:parent()`
        int NodeParent(lua_State* state);
        /// `node:children()`
        int NodeChildren(lua_State* state);
        /// `node:worldPosition(point)`
        int NodeWorldPosition(lua_State* state);
        /// `node:element(name)`
        int NodeElement(lua_State* state);
        /// `self:element(name)`
        int SelfElement(lua_State* state);
        /// `element:component(type)`, which the members of every type of UI element have
        int ElementComponent(lua_State* state);
        /// Pushes the object value of what @p found holds, `nil` for none; its error raised
        int PushFoundObject(lua_State* state, const std::expected<Optional<ScriptHandle>, ScriptError>& found);
        /// `node:remove()`
        int NodeRemove(lua_State* state);
        /// `node:exists()`
        int NodeExists(lua_State* state);
        /// `nil` for none, the error of @p found raised
        int PushFoundNode(lua_State* state, const std::expected<Optional<uint64_t>, ScriptError>& found);

        /// The result of a function that returns @p value
        int Push(lua_State* state, const ScriptValue& value);
        /// Leaves the value of a link of a method result on the stack; false, and nothing pushed, for one a script may not reach
        bool PushLink(lua_State* state, const LuauLink& link);
        TypeMembers& MembersOf(lua_State* state, const TypeInfo& type);
        /// Pushes the members table of the type of the object and the entry of the key in the slot 2
        void PushMember(lua_State* state, const TypeMembers& members);

        ScriptHost& _host;
        ILuauInstanceHost* _instances = nullptr;
        LuauGuard& _guard;
        lua_State* _running = nullptr;
        HashMap<const TypeInfo*, UniquePtr<TypeMembers>> _types;
        /// Per handle slot, the generation of the object value the cache table holds; 0 for none
        Vector<uint32_t> _generations;
        int _objects = 0;
        int _metatable = 0;
        /// What `bagi.vars` and `bagi.charts` may still add to the pool, which never frees
        InternBudget _newNames{ScriptHost::kMaxInternedBytes};
        int _nodeMetatable = 0;
        int _nodeMembers = 0;
        /// Node values by the number of their node, held weakly
        int _nodeValues = 0;
    };

}  // namespace BECore
