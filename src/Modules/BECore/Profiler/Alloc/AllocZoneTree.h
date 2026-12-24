#pragma once

#include <BECore/Profiler/Alloc/AllocSiteTable.h>
#include <BECore/Profiler/ProfileSite.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <atomic>
#include <cstdint>

namespace BECore {

    /// The number the sibling rows of a collected allocation tree are ordered by, the most first
    CORE_ENUM(AllocTreeSort, uint8_t, Bytes, Count)

    /// One node of the allocation tree: a zone on one call path, or what was allocated outside every zone
    struct AllocTreeRow {
        const ProfileSite* site = nullptr;  // nullptr: made outside every zone
        uint32_t depth = 0;                 // 0: no zone above it
        uint64_t calls = 0;
        uint64_t count = 0;  // allocations of this row and of every row below it
        uint64_t bytes = 0;
        uint64_t selfCount = 0;  // allocations made while this node was the innermost one
        uint64_t selfBytes = 0;

        /// The label of the zone for a report, as AllocSiteStats::ZoneLabel()
        [[nodiscard]] const char* ZoneLabel() const {
            return site != nullptr ? site->name : AllocSiteStats::kNoZone;
        }
    };

    /**
     * @brief Counts allocations per call path of zones (Alloc/CLAUDE.md, "Tree"): the table behind AllocTracker::CollectZoneTree().
     *
     * A node is a ProfileSite under a parent node, kept by the site's address (the site must live as long as the tree). Direct recursion
     * stays in one node.
     *
     * `constinit`-constructible, fixed storage. Enter, AddSelf and Reset never allocate, lock or log. A node is claimed once and never
     * removed, so a Position stays valid for the life of the tree, across Reset too.
     */
    class AllocZoneTree {
    public:
        static constexpr uint32_t kNodes = 4096;   // call paths, the root included
        static constexpr uint32_t kMaxDepth = 64;  // nodes on one path below the root
        static constexpr uint32_t kRoot = 0;       // outside every zone

        /// Where a thread is in the tree
        struct Position {
            uint32_t node = kRoot;
            uint32_t depth = 0;  // nodes between the root and this one, itself included
        };

        constexpr AllocZoneTree() = default;

        /// Counts one call of @p site made at @p parent and returns its position. When the path gets no node (a full or crowded table) or is
        /// kMaxDepth deep the answer is @p parent, no call is counted and the zone adds one to GetDropped()
        [[nodiscard]] Position Enter(Position parent, const ProfileSite& site);

        /// Counts one allocation of @p bytes made while @p node was the innermost one
        void AddSelf(uint32_t node, uint64_t bytes);

        /// Zones that got no node of their own, since the last Reset
        [[nodiscard]] uint64_t GetDropped() const;

        /// Zeroes the counters and the dropped count; the nodes stay
        void Reset();

        /// Refills @p out with the tree in preorder, siblings by @p sort; a node with no call and no allocation in its subtree is left out.
        /// Allocates only while @p out or the thread's scratch arena grows
        void Collect(Vector<AllocTreeRow>& out, AllocTreeSort sort) const;

    private:
        struct Node {
            std::atomic<uint64_t> key{0};  // 0: free (the root always); else the site and the parent node, packed
            std::atomic<uint64_t> calls{0};
            std::atomic<uint64_t> selfCount{0};
            std::atomic<uint64_t> selfBytes{0};
        };

        /// The node of @p key, claimed on first use; kRoot when its probes find neither the key nor a free slot
        uint32_t FindOrClaim(uint64_t key);

        Node _nodes[kNodes]{};
        std::atomic<uint64_t> _dropped{0};
    };

}  // namespace BECore
