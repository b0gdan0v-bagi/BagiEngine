#pragma once

#include <cstdint>

namespace BECore {

    /// What Jolt has asked the engine's allocator for. Counts only: Jolt's free is told neither a size nor an alignment, so no byte count can
    /// go down
    struct JoltMemoryStats {
        uint64_t liveBlocks = 0;
        uint64_t allocatedBlocks = 0;  // asked for since the start of the process, freed ones included
        uint64_t allocatedBytes = 0;   // the sizes asked for, as above
    };

    /**
     * The engine's process-wide hooks in Jolt: its blocks come from the global operator new (so the profiler counts them), its assertions are
     * the engine's, and its messages are warnings of the engine's log.
     */
    class JoltRuntime {
    public:
        JoltRuntime() = delete;

        /// Sets the hooks, once; thread-safe. It must precede the first block of Jolt, or that block meets the wrong free: it runs before
        /// main and from JoltJobSystem's constructor, and code that calls Jolt earlier calls it itself
        static void Install();

        /// Makes Jolt's factory and registers its shape and constraint types, once per process; thread-safe, and after Install(). Needed before the
        /// first world: a body cannot make a shape without them. Never undone, since a world may outlive the code that asked
        static void EnsureTypes();

        [[nodiscard]] static JoltMemoryStats GetMemoryStats();
    };

}  // namespace BECore
