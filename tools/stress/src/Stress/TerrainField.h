#pragma once

#include <BECore/Math/Vec3.h>
#include <BECore/Terrain/TerrainStrips.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore::Stress {

    /// The side of a square tile of the field, in metres, and the samples of its height map along it
    inline constexpr float kTerrainTileSize = 32.0f;
    inline constexpr uint32_t kTerrainTileSide = 65;
    /// The most tiles the scene builds: a greater count draws these
    inline constexpr uint32_t kMaxTerrainTiles = 1024;
    /// No ground of the field is higher, and none is below 0
    inline constexpr float kTerrainMaxHeight = 8.0f;

    /**
     * @brief The middle of tile @p index at height 0, the same on every machine.
     *
     * A bigger count keeps the first tiles where they are: the field grows sideways in turn and away towards -Z, from the two tiles beside the
     * origin, so it stays in front of a camera that looks towards -Z.
     */
    Vec3 PlaceTerrainTile(uint32_t index);

    /// The height of the seeded land under (@p x, @p z) of the scene, one function for every tile, so that the borders of neighbours agree
    float TerrainLandHeight(float x, float z);

    /// The heights of the tile around @p middle, laid out as a HeightField's, kTerrainTileSide a side
    Vector<float> MakeTerrainHeights(const Vec3& middle);

    /// The road of the tile around @p middle, in the tile's space: from its -X border to its +X one, where the neighbour's road goes on
    TerrainStrip MakeTerrainRoad(const Vec3& middle);

}  // namespace BECore::Stress
