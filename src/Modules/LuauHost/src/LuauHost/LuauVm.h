#pragma once

#include <BECore/Scripting/IScriptHost.h>
#include <BECore/Types/Types.h>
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
     * memory: run only scripts you trust. A compile or run error is a value with Luau's `chunk:line: message`. Main thread only.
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

        /// Makes the global @p name the object of @p object: how C++ gives a script an object it attached
        [[nodiscard]] std::expected<void, String> SetGlobal(StringView name, ScriptHandle object);

        /// A full garbage collection
        void CollectGarbage();

        /// A stopped collector frees nothing, so the growth of `heapBytes` is what was made meanwhile
        void SetGarbageCollection(bool running);

        [[nodiscard]] LuauMemoryStats GetMemoryStats() const;

    private:
        static void* Allocate(void* vm, void* block, size_t oldSize, size_t newSize);
        /// Takes the outcome of a load or a call off the stack, which is left as high as @p top
        std::expected<void, String> Finish(int status, int top);

        UniquePtr<LuauBinding> _binding;
        LuauMemoryStats _stats;
        lua_State* _state = nullptr;
    };

}  // namespace BECore
