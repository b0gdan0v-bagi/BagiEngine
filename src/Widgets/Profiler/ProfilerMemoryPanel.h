#pragma once

#include <BECore/Memory/ArenaStats.h>
#include <BECore/Memory/PoolStats.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Profiler/Alloc/AllocZoneTree.h>
#include <BECore/Profiler/FrameStats/FrameStatsCollector.h>
#include <BECore/Resource/LoadStats.h>
#include <BECore/Types/Types.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    /// An asset group as the Assets section shows it
    struct ProfilerAssetGroup {
        PoolString name;
        size_t items = 0;
        size_t loaded = 0;
        size_t failed = 0;
        uint64_t bytes = 0;
        float progress = 0.0f;
    };

    /// What the Assets section shows of a ResourceManager
    struct ProfilerAssets {
        uint64_t cacheBytes = 0;
        uint64_t budgetBytes = 0;  // 0: no budget
        size_t cacheCount = 0;
        size_t pending = 0;
        Vector<ProfilerAssetGroup> groups;  // by name
        Vector<LoadRecord> loads;           // the oldest first
    };

    /// The memory views of the Profiler panel: the heap, the frame arena, the arenas and pools, the allocations as a tree of zones, and the
    /// assets. Draws what it is given; only the heap totals are read live
    class ProfilerMemoryPanel {
    public:
        /// The heap totals (only when @p allocTracked), the frame arena of each frame of @p history, the arenas and the pools
        void DrawMemory(bool allocTracked, const Vector<FrameStats>& history, const Vector<ArenaStatsEntry>& arenas, const Vector<PoolStatsEntry>& pools);

        /// @p rows in preorder with their depth (AllocZoneTree::Collect); a node starts closed. @p dropped: zones the tree had no node for
        void DrawZoneTree(const Vector<AllocTreeRow>& rows, uint64_t dropped);

        /// The cache against its budget, the groups and the last loads, the newest first
        void DrawAssets(const ProfilerAssets& assets);

        /// Rows of the arena table the last DrawMemory submitted: those in view, none while the table is closed
        [[nodiscard]] size_t GetDrawnArenaRows() const {
            return _drawnArenaRows;
        }

        [[nodiscard]] size_t GetDrawnPoolRows() const {
            return _drawnPoolRows;
        }

        [[nodiscard]] size_t GetDrawnGroupRows() const {
            return _drawnGroupRows;
        }

        [[nodiscard]] size_t GetDrawnLoadRows() const {
            return _drawnLoadRows;
        }

    private:
        void DrawArenas(const Vector<ArenaStatsEntry>& arenas);
        void DrawPools(const Vector<PoolStatsEntry>& pools);
        void DrawGroups(const Vector<ProfilerAssetGroup>& groups);
        void DrawLoads(const Vector<LoadRecord>& loads);

        size_t _drawnArenaRows = 0;
        size_t _drawnPoolRows = 0;
        size_t _drawnGroupRows = 0;
        size_t _drawnLoadRows = 0;
    };

}  // namespace BECore
