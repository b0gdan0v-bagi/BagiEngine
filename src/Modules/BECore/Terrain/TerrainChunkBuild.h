#pragma once

#include <BECore/Math/Vec2.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/RefCounted/RefCounted.h>
#include <BECore/Renderer/Render3D/MeshData.h>
#include <BECore/Terrain/TerrainGeometry.h>
#include <BECore/Terrain/TerrainHeights.h>
#include <BECore/Terrain/TerrainStrips.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/PassKey.h>
#include <TaskSystem/Task.h>
#include <atomic>
#include <cstdint>

namespace BECore {

    /// What the ground of a tile is made of: a height map and what its TerrainComponent says of it
    struct TerrainSource {
        Vector<uint8_t> heightMap;  ///< the bytes of a `.r16`
        Vec2 size;
        float minHeight = 0.0f;
        float maxHeight = 0.0f;
        Vector<TerrainStrip> strips;
    };

    /// The ground of a tile
    struct TerrainGround {
        Vector<float> samples;  ///< of the height map, before the strips; empty when the ground was there before
        uint32_t side = 0;
        IntrusivePtr<const TerrainHeights> heights;  ///< null for a height map that does not read
    };

    /**
     * @brief The chunk meshes of one tile, and its ground where that is not there yet, made on a pool thread for the main one to take and upload
     *
     * The chunks come one by one in their order, so the first may be drawn while the last is made. Dropping the handle abandons the build at any
     * time: the task holds the request and the heights itself, writes into nothing else, and stops before its next chunk.
     */
    class TerrainChunkBuild final : public RefCountedAtomic {
    public:
        /// Starts the build of @p chunks of a tile that is cut as @p grid, in that order
        [[nodiscard]] static IntrusivePtr<TerrainChunkBuild> StartChunks(IntrusivePtr<const TerrainHeights> heights, const TerrainChunkGrid& grid, Vector<TerrainChunkLevel> chunks);

        /// Starts the cut of a tile and the build of each of its chunks at the level @p view asks, the nearest first; of no chunk without a view
        [[nodiscard]] static IntrusivePtr<TerrainChunkBuild> StartTile(IntrusivePtr<const TerrainHeights> heights, uint32_t chunkCells, const Optional<TerrainView>& view);

        /// StartTile() of the ground that is made of @p source first
        [[nodiscard]] static IntrusivePtr<TerrainChunkBuild> StartGround(TerrainSource source, uint32_t chunkCells, const Optional<TerrainView>& view);

        explicit TerrainChunkBuild(PassKey<TerrainChunkBuild>) {}

        /// The cut of StartTile() and StartGround(), once and once it is there; no chunks for a height map that does not read
        [[nodiscard]] Optional<TerrainCut> TakeCut();
        /// The ground of that cut, once and after TakeCut() gave it
        [[nodiscard]] TerrainGround TakeGround();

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
        void MakeGround();
        void CutTile();
        void MakeNext();

        // The task's once it runs
        Optional<TerrainSource> _source;  // of StartGround()
        uint32_t _chunkCells = 0;         // of a whole tile, with _view
        Optional<TerrainView> _view;
        bool _isWholeTile = false;

        // Written by the task before _isCut and read only after it; the meshes before the count of them in _madeCount
        IntrusivePtr<const TerrainHeights> _heights;  // given to the build, but for StartGround()
        Vector<float> _samples;                       // of StartGround()
        uint32_t _side = 0;
        TerrainCut _cut;  // of a whole tile
        TerrainChunkGrid _grid;
        Vector<TerrainChunkLevel> _chunks;
        Vector<MeshData> _meshes;  // parallel to _chunks
        std::atomic<bool> _isCut{false};
        std::atomic<size_t> _madeCount{0};

        size_t _droppedCount = 0;  // of the main thread, as the next one
        bool _isCutTaken = false;
    };

}  // namespace BECore
