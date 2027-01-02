#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/RefCounted/RefCounted.h>
#include <BECore/Renderer/Render3D/MeshData.h>
#include <BECore/Terrain/TerrainGeometry.h>
#include <BECore/Terrain/TerrainHeights.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/PassKey.h>
#include <TaskSystem/Task.h>
#include <atomic>
#include <cstdint>

namespace BECore {

    /**
     * @brief Chunk meshes of one tile made on a pool thread, for the main one to upload
     *
     * The chunks come one by one in their order, so the first may be drawn while the last is made. Dropping the handle abandons the build at any
     * time: the task holds the request and the heights itself, writes into nothing else, and stops before its next chunk.
     */
    class TerrainChunkBuild final : public RefCountedAtomic {
    public:
        /// Starts the build of @p chunks of a tile that is cut as @p grid, in that order
        [[nodiscard]] static IntrusivePtr<TerrainChunkBuild> StartChunks(IntrusivePtr<const TerrainHeights> heights, const TerrainChunkGrid& grid, Vector<TerrainChunkLevel> chunks);

        /// Starts the cut of a tile and the build of each of its chunks at the level @p view asks, the nearest first
        [[nodiscard]] static IntrusivePtr<TerrainChunkBuild> StartTile(IntrusivePtr<const TerrainHeights> heights, uint32_t chunkCells, const TerrainView& view);

        TerrainChunkBuild(PassKey<TerrainChunkBuild>, IntrusivePtr<const TerrainHeights> heights) : _heights(std::move(heights)) {}

        /// The cut of StartTile(), once and once it is there
        [[nodiscard]] Optional<TerrainCut> TakeCut();

        /// The chunk whose mesh is the next to upload; null while it is not made, and when none is left
        [[nodiscard]] const TerrainChunkLevel* FindMade() const;
        /// The mesh of FindMade(), which is not null
        [[nodiscard]] const MeshData& GetMesh() const;
        /// Lets go of that mesh: FindMade() is the next chunk from here on
        void DropMesh();

        /// Whether every chunk was made and its mesh dropped
        [[nodiscard]] bool IsOver() const;

    private:
        static IntrusivePtr<TerrainChunkBuild> Run(IntrusivePtr<TerrainChunkBuild> build);
        static Task<void> BuildInBackground(IntrusivePtr<TerrainChunkBuild> build);
        /// Whether the task's is the only handle left: nobody waits for these meshes
        [[nodiscard]] bool IsAbandoned() const;
        // Apart from the coroutine, which may carry no memory tag
        void CutTile();
        void MakeNext();

        const IntrusivePtr<const TerrainHeights> _heights;
        uint32_t _chunkCells = 0;     // of StartTile()
        Optional<TerrainView> _view;  // the same

        // Written by the task before _isCut and read only after it; the meshes before the count of them in _madeCount
        TerrainCut _cut;  // of StartTile()
        TerrainChunkGrid _grid;
        Vector<TerrainChunkLevel> _chunks;
        Vector<MeshData> _meshes;  // parallel to _chunks
        std::atomic<bool> _isCut{false};
        std::atomic<size_t> _madeCount{0};

        size_t _droppedCount = 0;  // of the main thread, as the next one
        bool _isCutTaken = false;
    };

}  // namespace BECore
