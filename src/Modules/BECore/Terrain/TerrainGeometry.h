#pragma once

#include <BECore/Math/Aabb.h>
#include <BECore/Renderer/Render3D/MeshData.h>
#include <BECore/Terrain/HeightField.h>
#include <cstdint>

namespace BECore {

    /// The smallest side of a chunk in cells, unless the whole tile has fewer
    constexpr uint32_t kMinTerrainChunkCells = 4;

    /// How a tile is cut into the square chunks that are culled and take their levels of detail on their own
    struct TerrainChunkGrid {
        uint32_t cells = 0;     ///< along a side of a chunk, a power of two
        uint32_t count = 0;     ///< chunks along a side of the tile
        uint32_t maxLevel = 0;  ///< at level l a chunk takes every 2^l-th sample; at this one it is a single quad
    };

    /// A tile cut into its chunks
    struct TerrainCut {
        TerrainChunkGrid grid;
        Vector<Aabb> bounds;  ///< TerrainChunkBounds() of each chunk, row by row
    };

    /// One mesh of a tile: a chunk, counted as TerrainCut::bounds, at a level
    struct TerrainChunkLevel {
        size_t chunk = 0;
        uint32_t level = 0;

        [[nodiscard]] bool operator==(const TerrainChunkLevel&) const = default;
    };

    /// Where a tile is seen from, which says what levels its chunks are drawn at
    struct TerrainView {
        Vec3 eye;  ///< in the space of the tile
        float lodDistance = 0.0f;
    };

    /// @p chunkCells is rounded down to a power of two and kept between kMinTerrainChunkCells and the cells of the tile. Zero chunks for an empty field
    [[nodiscard]] TerrainChunkGrid MakeTerrainChunkGrid(const HeightField& field, uint32_t chunkCells);

    /// The box around the samples of a chunk, in the space of the tile
    [[nodiscard]] Aabb TerrainChunkBounds(const HeightField& field, const TerrainChunkGrid& grid, uint32_t column, uint32_t row);

    [[nodiscard]] TerrainCut CutTerrain(const HeightField& field, uint32_t chunkCells);

    /**
     * @brief The mesh of one chunk, in the space of the tile, with u and v running from 0 to 1 over the whole tile
     *
     * @p column and @p row count chunks along X and Z. A @p level above the grid's last is the last. The four sides carry skirts: walls facing out of
     * the chunk, deep enough to close the gap to a neighbour of any level, so no chunk needs to know what is beside it. Near the bed of a strip a
     * coarse vertex is lowered into it, so no level rises over what lies there. A side on the tile's border with such a vertex also carries a wall
     * up to the full-resolution line, facing into the chunk, since the neighbouring tile does not see that bed. Both kinds of wall are lit and
     * shadowed as the vertices above them: the normal of a foot is therefore not unit (kWallFootNormalLength).
     */
    [[nodiscard]] MeshData MakeTerrainChunk(const HeightField& field, const TerrainChunkGrid& grid, uint32_t column, uint32_t row, uint32_t level);

    [[nodiscard]] MeshData MakeTerrainChunk(const HeightField& field, const TerrainChunkGrid& grid, const TerrainChunkLevel& chunk);

    /// From @p point to the nearest point of the chunk's box, 0 inside it
    [[nodiscard]] float TerrainChunkDistance(const Aabb& bounds, const Vec3& point);

    /// Level 0 nearer than @p lodDistance to the chunk's box, one more for each doubling of the distance, up to @p maxLevel. No distance is always 0
    [[nodiscard]] uint32_t SelectTerrainLevel(const Aabb& bounds, const Vec3& point, float lodDistance, uint32_t maxLevel);

    /// Every chunk of a tile at the level @p view asks, the nearest first
    [[nodiscard]] Vector<TerrainChunkLevel> SelectTerrainChunks(const TerrainCut& cut, const TerrainView& view);

}  // namespace BECore
