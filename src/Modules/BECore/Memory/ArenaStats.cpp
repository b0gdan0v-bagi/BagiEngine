#include "ArenaStats.h"

namespace BECore {

    namespace {

        struct Slot {
            SlotSeqlock seqlock;
            std::atomic<const char*> name{nullptr};
            std::atomic<uint64_t> capacity{0};
            std::atomic<uint64_t> used{0};
            std::atomic<uint64_t> peak{0};
            std::atomic<uint64_t> overflows{0};
            std::atomic<uint64_t> chunks{0};
            std::atomic<uint64_t> resets{0};

            void Load(ArenaStatsEntry& entry) const {
                entry.name = name.load(std::memory_order_relaxed);
                entry.capacity = capacity.load(std::memory_order_relaxed);
                entry.used = used.load(std::memory_order_relaxed);
                entry.peak = peak.load(std::memory_order_relaxed);
                entry.overflows = overflows.load(std::memory_order_relaxed);
                entry.chunks = chunks.load(std::memory_order_relaxed);
                entry.resets = resets.load(std::memory_order_relaxed);
            }
        };
        constinit StatsRegistry<Slot, ArenaStatsEntry, ArenaStats::kMaxArenas> g_registry;

        // Single writer: a plain store after a load, no read-modify-write on the arena's bump path
        void Add(std::atomic<uint64_t>& value, uint64_t delta) {
            value.store(value.load(std::memory_order_relaxed) + delta, std::memory_order_relaxed);
        }

    }  // namespace

    ArenaStatsSlot ArenaStatsSlot::Claim(const char* name) {
        return ArenaStatsSlot(g_registry.Claim([name](Slot& slot) {
            slot.name.store(name, std::memory_order_relaxed);
            slot.capacity.store(0, std::memory_order_relaxed);
            slot.used.store(0, std::memory_order_relaxed);
            slot.peak.store(0, std::memory_order_relaxed);
            slot.overflows.store(0, std::memory_order_relaxed);
            slot.chunks.store(0, std::memory_order_relaxed);
            slot.resets.store(0, std::memory_order_relaxed);
        }));
    }

    void ArenaStatsSlot::Release() {
        ReleaseFrom(g_registry);
    }

    void ArenaStatsSlot::PublishCapacity(uint64_t capacity, uint64_t chunks) {
        if (_index == kNoStatsSlot) {
            return;
        }
        Slot& slot = g_registry[_index];
        slot.capacity.store(capacity, std::memory_order_relaxed);
        slot.chunks.store(chunks, std::memory_order_relaxed);
    }

    void ArenaStatsSlot::PublishUsed(uint64_t used) {
        if (_index == kNoStatsSlot) {
            return;
        }
        Slot& slot = g_registry[_index];
        slot.used.store(used, std::memory_order_relaxed);
        if (used > slot.peak.load(std::memory_order_relaxed)) {
            slot.peak.store(used, std::memory_order_relaxed);
        }
    }

    void ArenaStatsSlot::CountOverflow() {
        if (_index != kNoStatsSlot) {
            Add(g_registry[_index].overflows, 1);
        }
    }

    void ArenaStatsSlot::CountReset() {
        if (_index != kNoStatsSlot) {
            Add(g_registry[_index].resets, 1);
        }
    }

    uint32_t ArenaStats::GetLiveCount() {
        return g_registry.GetLiveCount();
    }

    Vector<ArenaStatsEntry> GetArenaStats() {
        Vector<ArenaStatsEntry> entries;
        GetArenaStatsInto(entries);
        return entries;
    }

    void GetArenaStatsInto(Vector<ArenaStatsEntry>& out) {
        g_registry.CopyInto(out);
    }

    ArenaTotals GetArenaTotals() {
        ArenaTotals totals;
        g_registry.ForEach([&totals](const ArenaStatsEntry& entry) {
            totals.capacity += entry.capacity;
            totals.used += entry.used;
            totals.peak += entry.peak;
            totals.overflows += entry.overflows;
        });
        return totals;
    }

}  // namespace BECore
