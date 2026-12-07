#pragma once

#include <cstdint>

namespace BECore {

    /// The engine's allocator hook of Box2D: what Box2D holds and has asked for, and what the module keeps of what it gave back
    struct Box2dMemoryStats {
        uint64_t liveBlocks = 0;
        uint64_t liveBytes = 0;
        uint64_t allocatedBlocks = 0;  // asked for since the start of the process, freed ones included
        uint64_t heapBlocks = 0;       // those of allocatedBlocks that had to come from the heap
        uint64_t cachedBlocks = 0;     // given back and kept for a later request
        uint64_t cachedBytes = 0;
    };

    /**
     * The engine's process-wide hooks in Box2D: its blocks come from the global operator new (so the profiler counts them) and are recycled
     * until it holds none, its assertions are the engine's, and its messages are warnings of the engine's log.
     */
    class Box2dRuntime {
    public:
        Box2dRuntime() = delete;

        /// Sets the hooks, once; thread-safe. It must precede the first block of Box2D, or that block meets the wrong free: it runs before
        /// main and from Box2dTaskBridge::ApplyTo, and code that calls Box2D earlier calls it itself
        static void Install();

        [[nodiscard]] static Box2dMemoryStats GetMemoryStats();
    };

}  // namespace BECore
