#pragma once

#include <BECore/Scripting/ScriptHost.h>
#include <BECore/Scripting/ScriptValue.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <LuauHost/LuauData.h>
#include <LuauHost/LuauLimits.h>
#include <LuauHost/LuauRef.h>
#include <cstddef>
#include <cstdint>
#include <expected>

struct lua_State;

namespace BECore {

    class EventView;
    class ILuauNodeHost;
    class LuauBinding;

    /// What a VM has taken from the heap
    struct LuauMemoryStats {
        /// Blocks asked of the heap since the VM was made, and the bytes asked for by them
        uint64_t allocations = 0;
        uint64_t allocatedBytes = 0;
        uint64_t liveBlocks = 0;
        /// The bytes asked for by the blocks held now: what the memory cap counts
        size_t liveBytes = 0;
        /// The bytes of the VM's objects now, small ones that came out of a block it already had included
        size_t heapBytes = 0;
    };

    /// The losses LuauVm::ReadData names one by one
    inline constexpr size_t kMaxLuauDataLosses = 8;

    /// What LuauVm::ReadData took of a value
    struct LuauDataRead {
        /// Empty when the value itself is left out
        Optional<LuauData> data;
        /// `<key path>: <what>` for each part that is left out; past kMaxLuauDataLosses one more row counts the rest
        Vector<String> losses;
    };

    /// Values a call passes on, by their places in the frame of the running thread that is in the binding now
    struct LuauArguments {
        int first = 0;
        int count = 0;
    };

    /// What answers the methods an instance has besides its class's own, `component`, `find`, `on`, `listen` and `emit`; an instance is named by the number it was made with
    class ILuauInstanceHost {
    public:
        /**
         * @brief The component @p type of the node of @p instance, or of the node at @p path of its scene when a path is given; empty for none
         *
         * @p script picks one of the ScriptComponents of the node by its file, `bad_arguments` with another type. Without it the script component is
         * that of @p instance when no path is given, else the first.
         */
        [[nodiscard]] virtual std::expected<Optional<ScriptHandle>, ScriptError> FindComponent(uint32_t instance, Optional<StringView> path, StringView type, Optional<StringView> script) = 0;

        /// Calls @p handler on each event @p event, a global one or the member @p event of @p object, while @p instance lives
        [[nodiscard]] virtual std::expected<void, ScriptError> Subscribe(uint32_t instance, Optional<ScriptHandle> object, StringView event, LuauRef handler) = 0;

        /// Calls @p handler on each `self:emit` of @p name, of this scene, while @p instance lives
        [[nodiscard]] virtual std::expected<void, ScriptError> Listen(uint32_t instance, StringView name, LuauRef handler) = 0;

        /// Calls every listener of @p name with @p arguments before it returns, on the thread that holds them
        [[nodiscard]] virtual std::expected<void, ScriptError> Emit(uint32_t instance, StringView name, LuauArguments arguments) = 0;

        /// The object value of the system of the scene of @p instance whose script object is of the type @p name; empty for none and for a host with no scene
        [[nodiscard]] virtual std::expected<Optional<ScriptHandle>, ScriptError> FindSceneSystem(uint32_t /*instance*/, StringView /*name*/) {
            return Optional<ScriptHandle>{};
        }

        /// What answers `self:node` and the node values; null for a host with no scene, whose instances then have no `node`
        [[nodiscard]] virtual ILuauNodeHost* GetNodeHost() {
            return nullptr;
        }

    protected:
        ~ILuauInstanceHost() = default;
    };

    /**
     * @brief A Luau state whose scripts reach reflected objects through a script host: the global table `bagi` (CLAUDE.md)
     *
     * The hosts are borrowed and must outlive the VM. A call has a budget of safepoints and of time, the method and event calls of a
     * frame share one more (a method call may be left out of it, `LuauAllowance::Call`), and the VM has a memory cap (CLAUDE.md,
     * "Limits"): going over one is a run error `chunk:line: script limit: ...` that the script cannot catch for good. A compile
     * error is a value `chunk:line: message`, a run error the same followed by the stack trace. The library is frozen and what of it
     * could run unbounded is refused or cut (CLAUDE.md, "The sandbox"). Every method may be called while a script of the VM runs
     * (from a method it called, in a coroutine too). `print` writes to the engine log. Main thread only.
     */
    class LuauVm {
    public:
        explicit LuauVm(ScriptHost& host, ILuauInstanceHost* instances = nullptr, const LuauLimits& limits = {});
        ~LuauVm();

        LuauVm(const LuauVm&) = delete;
        LuauVm& operator=(const LuauVm&) = delete;

        /// Compiles @p source and runs it as the chunk @p chunkName, which the messages name
        [[nodiscard]] std::expected<void, String> Run(StringView chunkName, StringView source);

        /// Calls the global function @p name with no argument and drops what it returns
        [[nodiscard]] std::expected<void, String> CallGlobal(StringView name);

        /// Compiles @p source, runs it as the chunk @p chunkName and keeps the table it has to return: the class
        [[nodiscard]] std::expected<LuauRef, String> LoadClass(StringView chunkName, StringView source);

        /**
         * @brief A new table that reads @p scriptClass through `__index`, so that a write to the instance never reaches the class
         *
         * With an instance host and a non-zero @p id it also has `self:component(type)`, `self:find(path, type)`,
         * `self:on(...)`, `self:listen(name, handler)`, `self:emit(name, ...)` and, with a node host, `self:node`, `self:element`, `self:spawn` and `self:clone` (CLAUDE.md), asked of the host under
         * @p id; a member of the class wins over them.
         */
        [[nodiscard]] std::expected<LuauRef, String> NewInstance(const LuauRef& scriptClass, uint32_t id = 0);

        /// Makes @p value the field `object[name]` of the table itself, past its metamethods; refused for a table a script froze
        [[nodiscard]] std::expected<void, String> SetMember(const LuauRef& object, StringView name, const ScriptValue& value);

        /// SetMember() of the node value of the node @p node (ILuauNodeHost), `nil` for none
        [[nodiscard]] std::expected<void, String> SetNodeMember(const LuauRef& object, StringView name, Optional<uint64_t> node);

        /// SetMember() of a new list of the node values of @p nodes, from 1
        [[nodiscard]] std::expected<void, String> SetNodeListMember(const LuauRef& object, StringView name, const Vector<uint64_t>& nodes);

        /// Whether `object[name]` is a function, what the class inherits included; a script's `__index` may run
        [[nodiscard]] std::expected<bool, String> HasMethod(const LuauRef& object, StringView name);

        /// Calls `object:method()`, `object:method(number)` or `object:method(value)` and drops what it returns
        [[nodiscard]] std::expected<void, String> CallMethod(const LuauRef& object, StringView method, LuauAllowance allowance = LuauAllowance::Frame);
        [[nodiscard]] std::expected<void, String> CallMethod(const LuauRef& object, StringView method, double argument);
        [[nodiscard]] std::expected<void, String> CallMethod(const LuauRef& object, StringView method, const LuauRef& argument, LuauAllowance allowance = LuauAllowance::Frame);

        /// `function(self, payload)`, the payload being the table of the reflected fields of @p event; a `NodeId` of it is a node value, `nil` with no node host
        [[nodiscard]] std::expected<void, String> CallWithEvent(const LuauRef& function, const LuauRef& self, const EventView& event);

        /// `function(self, ...)`, the further arguments being @p arguments of the running thread
        [[nodiscard]] std::expected<void, String> CallWithArguments(const LuauRef& function, const LuauRef& self, LuauArguments arguments);

        /// `object:method(...)` with @p arguments of the running thread. What it returns is left on top of that thread, the count given; an error has no stack trace
        [[nodiscard]] std::expected<int, String> CallForAll(const LuauRef& object, StringView method, LuauArguments arguments);

        /// `object:method()` with its first result kept; empty when it is `nil` or there is none
        [[nodiscard]] std::expected<LuauRef, String> CallForValue(const LuauRef& object, StringView method, LuauAllowance allowance = LuauAllowance::Frame);

        /// Compiles @p source as `LoadClass` would and runs nothing: `chunk:line: message` when it does not compile
        [[nodiscard]] static Optional<String> CheckSyntax(StringView chunkName, StringView source);

        /**
         * @brief @p value as plain data: booleans, finite numbers, texts, vectors and tables of them by text or whole number keys
         *
         * What else it holds (a function, userdata, a coroutine), a table that holds itself and what is over the limits of LuauData.h
         * is left out and named with its key path, which starts with @p root. A table is read raw: no metamethod runs.
         */
        [[nodiscard]] LuauDataRead ReadData(const LuauRef& value, StringView root);

        /// A new value of @p data, which is within the limits of LuauData.h
        [[nodiscard]] std::expected<LuauRef, String> MakeData(const LuauData& data);

        /// The state of `math.random`, which all scripts of the VM draw from
        [[nodiscard]] uint64_t GetRandomState() const;
        /// `math.random` then gives what it gave after GetRandomState() answered @p state
        void SetRandomState(uint64_t state);

        /// Makes the global @p name the object of @p object: how C++ gives a script an object it attached
        [[nodiscard]] std::expected<void, String> SetGlobal(StringView name, ScriptHandle object);

        [[nodiscard]] const LuauLimits& GetLimits() const {
            return _guard.GetLimits();
        }

        /// Replaces the budgets, between calls
        void SetLimits(const LuauLimits& limits) {
            _guard.SetLimits(limits);
        }

        /**
         * @brief Calls @p access with a thread of the VM on whose stack @p value is on top, with the memory cap lifted, and then restores the stack
         *
         * For raw reads and writes alone: nothing is protected, so @p access must run no metamethod and raise no error.
         */
        [[nodiscard]] std::expected<void, String> Access(const LuauRef& value, FunctionRef<void(lua_State*)> access);

        /// A full garbage collection
        void CollectGarbage();

        /// A stopped collector frees nothing, so the growth of `heapBytes` is what was made meanwhile. For tests
        void SetGarbageCollection(bool running);

        [[nodiscard]] LuauMemoryStats GetMemoryStats() const;

        /// Which limit the last entry that ran script code tripped
        [[nodiscard]] LuauLimit GetTrippedLimit() const {
            return _guard.Tripped();
        }

        /// Whether the method and event calls of this frame have spent their budget, so that another would only be refused
        [[nodiscard]] bool IsFrameBudgetSpent() const {
            return _guard.IsFrameBudgetSpent();
        }

    private:
        /// The thread an entry works on and how high its stack was
        struct Frame {
            lua_State* thread = nullptr;
            int top = 0;
        };

        static void* Allocate(void* vm, void* block, size_t oldSize, size_t newSize);

        /// The running thread, else the main one, with room for what an entry pushes
        [[nodiscard]] std::expected<Frame, String> Enter();
        /// `Enter`, then the call trampoline, @p object and the name: the arguments go on top
        [[nodiscard]] std::expected<Frame, String> EnterMethod(const LuauRef& object, StringView method);
        /// Calls the function under the @p arguments on top and takes @p results, which may be all there are; @p traced adds the stack to an error
        int Protected(const Frame& frame, int arguments, int results, LuauAllowance allowance, bool traced = true);
        /// Takes the outcome of a load or a call off the stack, which is left as high as the frame found it
        std::expected<void, String> Finish(const Frame& frame, int status);
        /// Runs a method entered by `EnterMethod` with @p arguments more values on top
        std::expected<void, String> FinishMethod(const Frame& frame, int arguments, LuauAllowance allowance);
        /// Writes into `object[name]`, past its metamethods, the value @p push leaves on the thread, or gives its refusal
        std::expected<void, String> SetRaw(const LuauRef& object, StringView name, FunctionRef<Optional<String>(lua_State*)> push);
        /// The value on top as a kept one; empty for `nil`
        [[nodiscard]] LuauRef Keep(lua_State* thread);

        // Before the binding, which holds it
        LuauGuard _guard;
        UniquePtr<LuauBinding> _binding;
        LuauMemoryStats _stats;
        lua_State* _state = nullptr;
        // Registry references of the functions every call goes through, made once: a closure made per call would allocate
        int _traceback = 0;
        int _trampoline = 0;
        int _position = 0;
        int _trampolineAll = 0;
        int _lookup = 0;
        int _define = 0;
        int _deliver = 0;
    };

}  // namespace BECore
