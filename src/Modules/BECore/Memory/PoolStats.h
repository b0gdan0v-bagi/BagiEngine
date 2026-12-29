#pragma once

#include <BECore/Memory/StatsRegistry.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    /// The counters of one block pool, copied out of the registry
    struct PoolStatsEntry {
        const char* name = "";
        uint64_t blockSize = 0;    // bytes of one block, as the pool strides them
        uint64_t live = 0;         // blocks handed out and not given back
        uint64_t peak = 0;         // the most `live` ever was
        uint64_t pages = 0;        // pages held now
        uint64_t pageBytes = 0;    // bytes of every page held
        uint64_t allocations = 0;  // Allocate() calls, a running total
    };

    /// The counters summed over every pool alive
    struct PoolTotals {
        uint64_t liveBlocks = 0;
        uint64_t liveBytes = 0;  // live blocks times their pool's block size
        uint64_t pages = 0;
        uint64_t pageBytes = 0;
    };

    /**
     * @brief The handle of one block pool's counters in the static registry (Memory/CLAUDE.md, "The registry").
     *
     * The same table scheme as ArenaStatsSlot: a `constinit` table, claim and release without a lock or an allocation, readers copy numbers and never hold a
     * pointer to a pool. The difference is the writer: a pool claimed as single-thread has one writer and its counters are a relaxed load and store. A
     * concurrent pool has many: a ConcurrentBlockPool publishes its totals with SetCounts and counts its pages with a relaxed `fetch_add`. OnAllocate and
     * OnFree of a concurrent slot use `fetch_add` too, for a pool that counts block by block (no engine pool does). A default-constructed handle is "none":
     * every call is a no-op, which is also what a pool gets when the table is full.
     */
    class PoolStatsSlot : public StatsSlotHandle<PoolStatsSlot> {
    public:
        constexpr PoolStatsSlot() = default;

        /// Claims a free slot for a pool called @p name (a string literal: the registry keeps the pointer); "none" when the table is full
        [[nodiscard]] static PoolStatsSlot Claim(const char* name, uint64_t blockSize, bool concurrent);

        /// Gives the slot back to the table; the handle becomes "none". Safe to call twice
        void Release();

        /// A block was handed out: one more live, one more allocation; raises the peak
        void OnAllocate();
        /// A block came back
        void OnFree();
        /// Sets the totals of a pool that counts elsewhere and publishes now and then (a ConcurrentBlockPool): @p live blocks out, @p allocations ever; raises the peak
        void SetCounts(uint64_t live, uint64_t allocations);
        /// A page of @p pageBytes was taken from the heap
        void OnPage(uint64_t pageBytes);

    private:
        constexpr PoolStatsSlot(uint32_t index, bool concurrent) : StatsSlotHandle(index), _concurrent(concurrent) {}

        bool _concurrent = false;
    };

    namespace PoolStats {

        /// Pools counted at once; a pool that finds the table full runs uncounted
        constexpr uint32_t kMaxPools = 256;

        /// Pools with a slot now. Tests use it to see that a dead pool left nothing behind
        [[nodiscard]] uint32_t GetLiveCount();

    }  // namespace PoolStats

    /// A snapshot of every pool alive (allocates: never on a frame path)
    [[nodiscard]] Vector<PoolStatsEntry> GetPoolStats();

    /// GetPoolStats into @p out, which keeps its capacity: a reader that asks every frame allocates only while the list grows
    void GetPoolStatsInto(Vector<PoolStatsEntry>& out);

    /// The sums of the pools alive, without allocating (FrameStats takes them every frame)
    [[nodiscard]] PoolTotals GetPoolTotals();

}  // namespace BECore
