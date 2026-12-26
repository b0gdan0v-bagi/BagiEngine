#pragma once

#include <BECore/Math/Vec2.h>
#include <BECore/Terrain/TerrainMath.h>
#include <BECore/Terrain/TerrainStrips.h>
#include <BECore/Types/Types.h>
#include <cstdint>
#include <expected>

namespace BECore {

    /// The finest lattice of TerrainNoise, in metres
    constexpr float kMinTerrainWavelength = 0.01f;

    /// The whole tile at one height
    struct TerrainLevel {
        float height = 0.0f;
    };

    /**
     * @brief Value noise added to the ground: a number from -`amplitude` to `amplitude` at each corner of a lattice of `wavelength` metres, blended between them
     *
     * The lattice is read at the tile's own x and z moved by the offsets, so tiles that give the world (x, z) of their middles agree on a shared border.
     */
    struct TerrainNoise {
        float amplitude = 1.0f;
        float wavelength = 16.0f;
        uint32_t seed = 0;
        float offsetX = 0.0f;
        float offsetZ = 0.0f;
    };

    /// A smooth bell of `height` added at (x, z), gone at `radius`; a negative height is a hollow
    struct TerrainHill {
        float x = 0.0f;
        float z = 0.0f;
        float radius = 8.0f;
        float height = 2.0f;
    };

    /// A flat place at `height` within `radius` of (x, z), blending back to the ground over `blend` beyond it
    struct TerrainFlat {
        float x = 0.0f;
        float z = 0.0f;
        float radius = 4.0f;
        float blend = 4.0f;
        float height = 0.0f;
    };

    /// One operation of ShapeTerrain(), in the tile's own metres: x and z from its middle, heights above its node. A TerrainStrip cuts a road
    /// bed as the strips of a TerrainComponent do, but into the file
    using TerrainShape = Variant<TerrainLevel, TerrainNoise, TerrainHill, TerrainFlat, TerrainStrip>;

    /// A height map as ShapeTerrain() leaves it
    struct ShapedTerrain {
        Vector<uint8_t> bytes;  ///< of the `.r16` file
        uint32_t side = 0;      ///< samples a side
        float lowest = 0.0f;    ///< of the samples of `bytes`, in metres
        float highest = 0.0f;
        uint32_t clipped = 0;  ///< samples that the operations left outside the range and that are held at its end
    };

    /// The samples a side of the `.r16` file @p bytes, or why it is no height map
    [[nodiscard]] std::expected<uint32_t, String> FindR16Side(Span<const uint8_t> bytes);

    /// The bytes of a `.r16` file of @p side x @p side samples of 0, the lowest height
    [[nodiscard]] std::expected<Vector<uint8_t>, String> MakeFlatR16(uint32_t side);

    /**
     * @brief The `.r16` file @p bytes of a tile of @p size metres after @p shapes, in order
     *
     * @p minHeight and @p maxHeight are what a sample of 0 and of kMaxRawHeightSample stand for; @p maxHeight is above @p minHeight. A sample that
     * no operation changed keeps its bytes. Any parameter that is not finite or out of its domain refuses the whole call.
     */
    [[nodiscard]] std::expected<ShapedTerrain, String> ShapeTerrain(Span<const uint8_t> bytes, const Vec2& size, float minHeight, float maxHeight, Span<const TerrainShape> shapes);

}  // namespace BECore
