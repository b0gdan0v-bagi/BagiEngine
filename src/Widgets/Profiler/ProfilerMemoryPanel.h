#pragma once

#include <BECore/Memory/ArenaStats.h>
#include <BECore/Memory/PoolStats.h>
#include <BECore/Profiler/Alloc/AllocZoneTree.h>
#include <BECore/Profiler/FrameStats/FrameStatsCollector.h>
#include <BECore/Types/Types.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    /// The memory views of the Profiler panel: the heap, the frame arena, the arenas and pools, and the allocations as a tree of zones. Draws
    /// what it is given; only the heap totals are read live
    class ProfilerMemoryPanel {
    public:
        /// The heap totals (only when @p allocTracked), the frame arena of each frame of @p history, the arenas and the pools
        void DrawMemory(bool allocTracked, const Vector<FrameStats>& history, const Vector<ArenaStatsEntry>& arenas, const Vector<PoolStatsEntry>& pools);

        /// @p rows in preorder with their depth (AllocZoneTree::Collect); a node starts closed. @p dropped: zones the tree had no node for
        void DrawZoneTree(const Vector<AllocTreeRow>& rows, uint64_t dropped);

        /// Rows of the arena table the last DrawMemory submitted: those in view, none while the table is closed
        [[nodiscard]] size_t GetDrawnArenaRows() const {
            return _drawnArenaRows;
        }

        [[nodiscard]] size_t GetDrawnPoolRows() const {
            return _drawnPoolRows;
        }

    private:
        void DrawArenas(const Vector<ArenaStatsEntry>& arenas);
        void DrawPools(const Vector<PoolStatsEntry>& pools);

        size_t _drawnArenaRows = 0;
        size_t _drawnPoolRows = 0;
    };

}  // namespace BECore
