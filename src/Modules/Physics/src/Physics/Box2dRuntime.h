#pragma once

#include <cstdint>

namespace BECore {

    /// What Box2D has taken from the heap through the engine's allocator hook
    struct Box2dMemoryStats {
        uint64_t liveBlocks = 0;
        uint64_t liveBytes = 0;
        uint64_t allocatedBlocks = 0;  // since the start of the process, freed ones included
    };

    /**
     * The engine's process-wide hooks in Box2D: its blocks come from the global operator new (so the profiler counts them), its assertions
     * are the engine's, and its messages are warnings of the engine's log.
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
