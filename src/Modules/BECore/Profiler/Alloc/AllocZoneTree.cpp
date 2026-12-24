#include "AllocZoneTree.h"

#include <BECore/Memory/ArenaAllocator.h>
#include <BECore/Memory/ScratchArena.h>
#include <bit>

namespace BECore {

    namespace {

        // A key is one word, so a claim publishes the site and the parent together: the site's address without its alignment zeros above
        // the parent's node. A real site is never 0, so neither is its key
        constexpr uint32_t kNodeBits = 12;
        static_assert((1u << kNodeBits) == AllocZoneTree::kNodes, "a parent node must fit in kNodeBits");
        constexpr uint32_t kSiteShift = std::countr_zero(alignof(ProfileSite));
        constexpr uint64_t kKeyHashMultiplier = 0x9E3779B97F4A7C15ull;  // 2^64 / golden ratio: keys differ in a few low bits
        constexpr uint32_t kKeyHashShift = 40;                          // the top 24 bits of the product pick the first slot
        // A path with no node walks the run of taken slots at every Enter, which in a full table is the whole table: give up after this many
        constexpr uint32_t kProbeLimit = 64;

        /// 0 for an address too high to pack
        uint64_t MakeKey(uint32_t parent, const ProfileSite& site) {
            const uint64_t address = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(&site)) >> kSiteShift;
            return (address >> (64 - kNodeBits)) == 0 ? (address << kNodeBits) | parent : 0;
        }

        const ProfileSite* SiteOf(uint64_t key) {
            return reinterpret_cast<const ProfileSite*>(static_cast<uintptr_t>((key >> kNodeBits) << kSiteShift));
        }

        uint32_t ParentOf(uint64_t key) {
            return static_cast<uint32_t>(key & (AllocZoneTree::kNodes - 1));
        }

        /// One node as Collect read it
        struct Snapshot {
            const ProfileSite* site = nullptr;
            uint32_t node = AllocZoneTree::kRoot;
            uint32_t parent = AllocZoneTree::kRoot;
            uint64_t calls = 0;
            uint64_t selfCount = 0;
            uint64_t selfBytes = 0;
            uint64_t count = 0;  // inclusive
            uint64_t bytes = 0;
            bool shown = false;  // a call or an allocation somewhere in its subtree
        };

        const char* NameOf(const Snapshot& snapshot) {
            return snapshot.site != nullptr ? snapshot.site->name : AllocSiteStats::kNoZone;
        }

        /// The siblings of one parent that are still to be written
        struct Range {
            const Snapshot* next = nullptr;
            const Snapshot* end = nullptr;
        };

    }  // namespace

    AllocZoneTree::Position AllocZoneTree::Enter(Position parent, const ProfileSite& site) {
        // relaxed: the thread that holds a position has already seen its key
        if (parent.node != kRoot && SiteOf(_nodes[parent.node].key.load(std::memory_order_relaxed)) == &site) {
            _nodes[parent.node].calls.fetch_add(1, std::memory_order_relaxed);
            return parent;
        }
        if (parent.depth < kMaxDepth) {
            if (const uint64_t key = MakeKey(parent.node, site); key != 0) {
                if (const uint32_t node = FindOrClaim(key); node != kRoot) {
                    _nodes[node].calls.fetch_add(1, std::memory_order_relaxed);
                    return {node, parent.depth + 1};
                }
            }
        }
        _dropped.fetch_add(1, std::memory_order_relaxed);
        return parent;
    }

    uint32_t AllocZoneTree::FindOrClaim(uint64_t key) {
        constexpr uint32_t kSlots = kNodes - 1;  // every node but the root
        const uint64_t hash = (key * kKeyHashMultiplier) >> kKeyHashShift;
        for (uint32_t probe = 0; probe < kProbeLimit; ++probe) {
            const uint32_t node = 1 + static_cast<uint32_t>((hash + probe) % kSlots);
            std::atomic<uint64_t>& slot = _nodes[node].key;
            uint64_t current = slot.load(std::memory_order_acquire);
            if (current == 0 && slot.compare_exchange_strong(current, key, std::memory_order_acq_rel, std::memory_order_acquire)) {
                current = key;
            }
            // a lost claim leaves the winner's key in current: it may be this very path
            if (current == key) {
                return node;
            }
        }
        return kRoot;
    }

    void AllocZoneTree::AddSelf(uint32_t node, uint64_t bytes) {
        _nodes[node].selfCount.fetch_add(1, std::memory_order_relaxed);
        _nodes[node].selfBytes.fetch_add(bytes, std::memory_order_relaxed);
    }

    uint64_t AllocZoneTree::GetDropped() const {
        return _dropped.load(std::memory_order_relaxed);
    }

    void AllocZoneTree::Reset() {
        for (Node& node : _nodes) {
            node.calls.store(0, std::memory_order_relaxed);
            node.selfCount.store(0, std::memory_order_relaxed);
            node.selfBytes.store(0, std::memory_order_relaxed);
        }
        _dropped.store(0, std::memory_order_relaxed);
    }

    void AllocZoneTree::Collect(Vector<AllocTreeRow>& out, AllocTreeSort sort) const {
        constexpr uint16_t kAbsent = UINT16_MAX;
        const ScratchScope scratch;

        size_t claimed = 1;  // the root
        for (const Node& node : _nodes) {
            claimed += node.key.load(std::memory_order_relaxed) != 0 ? 1 : 0;
        }
        ArenaVector<Snapshot> nodes;
        nodes.reserve(claimed);
        ArenaVector<uint16_t> indexOf(kNodes, kAbsent);
        for (uint32_t node = 0; node < kNodes; ++node) {
            const uint64_t key = _nodes[node].key.load(std::memory_order_acquire);
            Snapshot snapshot{.node = node,
                              .calls = _nodes[node].calls.load(std::memory_order_relaxed),
                              .selfCount = _nodes[node].selfCount.load(std::memory_order_relaxed),
                              .selfBytes = _nodes[node].selfBytes.load(std::memory_order_relaxed)};
            if (key != 0) {
                snapshot.site = SiteOf(key);
                snapshot.parent = ParentOf(key);
                indexOf[node] = static_cast<uint16_t>(nodes.size());
            } else if (node != kRoot || snapshot.selfCount == 0) {
                continue;  // the root is a row (no zone, no children of its own) only with allocations
            }
            nodes.push_back(snapshot);
        }

        // The inclusive numbers come from the self counters read above, so no row is smaller than the rows below it, whatever the other
        // threads add meanwhile. A node claimed during the read may miss its parent: it is then unreachable and left to the next read
        for (const Snapshot& node : nodes) {
            if (node.calls == 0 && node.selfCount == 0) {
                continue;
            }
            for (uint16_t index = static_cast<uint16_t>(&node - nodes.data()); index != kAbsent;) {
                Snapshot& above = nodes[index];
                above.count += node.selfCount;
                above.bytes += node.selfBytes;
                above.shown = true;
                index = above.parent != kRoot ? indexOf[above.parent] : kAbsent;
            }
        }
        nodes.erase(std::remove_if(nodes.begin(), nodes.end(), [](const Snapshot& node) { return !node.shown; }), nodes.end());

        const bool byBytes = sort == AllocTreeSort::Bytes;
        std::sort(nodes.begin(), nodes.end(), [byBytes](const Snapshot& a, const Snapshot& b) {
            if (a.parent != b.parent) {
                return a.parent < b.parent;
            }
            if (const uint64_t first = byBytes ? a.bytes : a.count, other = byBytes ? b.bytes : b.count; first != other) {
                return first > other;
            }
            if (const uint64_t second = byBytes ? a.count : a.bytes, other = byBytes ? b.count : b.bytes; second != other) {
                return second > other;
            }
            if (const int order = std::strcmp(NameOf(a), NameOf(b)); order != 0) {
                return order < 0;
            }
            return a.node < b.node;
        });
        const auto childrenOf = [&nodes](uint32_t parent) {
            const Snapshot* first = std::lower_bound(nodes.begin(), nodes.end(), parent, [](const Snapshot& node, uint32_t value) { return node.parent < value; });
            const Snapshot* last = std::upper_bound(first, static_cast<const Snapshot*>(nodes.end()), parent, [](uint32_t value, const Snapshot& node) { return value < node.parent; });
            return Range{first, last};
        };

        out.clear();
        out.reserve(nodes.size());
        // A stack of open sibling ranges instead of recursion: a path is at most kMaxDepth long
        Array<Range, kMaxDepth> open;
        open[0] = childrenOf(kRoot);
        for (uint32_t depth = 0;;) {
            if (open[depth].next == open[depth].end) {
                if (depth == 0) {
                    break;
                }
                --depth;
                continue;
            }
            const Snapshot& node = *open[depth].next++;
            out.push_back({node.site, depth, node.calls, node.count, node.bytes, node.selfCount, node.selfBytes});
            if (node.node != kRoot && depth + 1 < kMaxDepth) {
                open[++depth] = childrenOf(node.node);
            }
        }
    }

}  // namespace BECore
