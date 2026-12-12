#pragma once

#include <BECore/Scripting/IScriptHost.h>
#include <BECore/Types/Types.h>
#include <LuauHost/LuauRef.h>
#include <cstddef>
#include <cstdint>
#include <expected>

struct lua_State;

namespace BECore {

    class LuauBinding;

    /// What a VM has taken from the heap
    struct LuauMemoryStats {
        /// Blocks asked of the heap since the VM was made, and the bytes asked for by them
        uint64_t allocations = 0;
        uint64_t allocatedBytes = 0;
        uint64_t liveBlocks = 0;
        /// The bytes of the VM's objects now, small ones that came out of a block it already had included
        size_t heapBytes = 0;
    };

    /**
     * @brief A Luau state whose scripts reach reflected objects through a script host: the global table `bagi` (CLAUDE.md)
     *
     * The host is borrowed and must outlive the VM. The standard libraries are open and there is no sandbox and no limit on time or
     * memory: run only scripts you trust. A compile error is a value `chunk:line: message`, a run error the same followed by the
     * stack trace. Every method may be called while a script of the VM runs (from a method it called, in a coroutine too).
     * `print` writes to the engine log. Main thread only.
     */
    class LuauVm {
    public:
        explicit LuauVm(IScriptHost& host);
        ~LuauVm();

        LuauVm(const LuauVm&) = delete;
        LuauVm& operator=(const LuauVm&) = delete;

        /// Compiles @p source and runs it as the chunk @p chunkName, which the messages name
        [[nodiscard]] std::expected<void, String> Run(StringView chunkName, StringView source);

        /// Calls the global function @p name with no argument and drops what it returns
        [[nodiscard]] std::expected<void, String> CallGlobal(StringView name);

        /// Compiles @p source, runs it as the chunk @p chunkName and keeps the table it has to return: the class
        [[nodiscard]] std::expected<LuauRef, String> LoadClass(StringView chunkName, StringView source);

        /// A new table that reads @p scriptClass through `__index`, so that a write to the instance never reaches the class
        [[nodiscard]] std::expected<LuauRef, String> NewInstance(const LuauRef& scriptClass);

        /// Whether `object[name]` is a function, what the class inherits included; a script's `__index` may run
        [[nodiscard]] std::expected<bool, String> HasMethod(const LuauRef& object, StringView name);

        /// Calls `object:method()`, `object:method(number)` or `object:method(value)` and drops what it returns
        [[nodiscard]] std::expected<void, String> CallMethod(const LuauRef& object, StringView method);
        [[nodiscard]] std::expected<void, String> CallMethod(const LuauRef& object, StringView method, double argument);
        [[nodiscard]] std::expected<void, String> CallMethod(const LuauRef& object, StringView method, const LuauRef& argument);

        /// `object:method()` with its first result kept; empty when it is `nil` or there is none
        [[nodiscard]] std::expected<LuauRef, String> CallForValue(const LuauRef& object, StringView method);

        /// Compiles @p source as `LoadClass` would and runs nothing: `chunk:line: message` when it does not compile
        [[nodiscard]] static Optional<String> CheckSyntax(StringView chunkName, StringView source);

        /// Makes the global @p name the object of @p object: how C++ gives a script an object it attached
        [[nodiscard]] std::expected<void, String> SetGlobal(StringView name, ScriptHandle object);

        /// A full garbage collection
        void CollectGarbage();

        /// A stopped collector frees nothing, so the growth of `heapBytes` is what was made meanwhile
        void SetGarbageCollection(bool running);

        [[nodiscard]] LuauMemoryStats GetMemoryStats() const;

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
        /// Calls the function under the @p arguments on top with the traceback handler and takes @p results
        int Protected(const Frame& frame, int arguments, int results);
        /// Takes the outcome of a load or a call off the stack, which is left as high as the frame found it
        std::expected<void, String> Finish(const Frame& frame, int status);
        /// Runs a method entered by `EnterMethod` with @p arguments more values on top
        std::expected<void, String> FinishMethod(const Frame& frame, int arguments);
        /// The value on top as a kept one; empty for `nil`
        [[nodiscard]] LuauRef Keep(lua_State* thread);

        UniquePtr<LuauBinding> _binding;
        LuauMemoryStats _stats;
        lua_State* _state = nullptr;
        // Registry references of the functions every call goes through, made once: a closure made per call would allocate
        int _traceback = 0;
        int _trampoline = 0;
        int _lookup = 0;
    };

}  // namespace BECore
