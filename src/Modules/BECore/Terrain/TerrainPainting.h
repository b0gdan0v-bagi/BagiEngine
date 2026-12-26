#pragma once

#include <BECore/Math/Vec3.h>
#include <BECore/Terrain/HeightField.h>
#include <BECore/Types/Types.h>
#include <cstdint>
#include <expected>

namespace BECore {

    /// Of the `Terrain` material family
    constexpr uint32_t kTerrainLayers = 4;
    constexpr uint32_t kDefaultWeightMapSide = 256;
    constexpr uint32_t kMinWeightMapSide = 4;
    constexpr uint32_t kMaxWeightMapSide = 4096;

    /// The whole tile
    struct TerrainFill {};

    /// Where the ground is steep, in degrees from level: nothing at `from`, all from `to` on, a smooth ramp between. `from` above `to` turns it round
    struct TerrainSlopeBand {
        float from = 25.0f;
        float to = 40.0f;
    };

    /// Where the ground is high, in metres above the node, ramped as TerrainSlopeBand
    struct TerrainHeightBand {
        float from = 0.0f;
        float to = 1.0f;
    };

    /// All within `radius` of (x, z), gone over `blend` beyond it
    struct TerrainCircle {
        float x = 0.0f;
        float z = 0.0f;
        float radius = 4.0f;
        float blend = 2.0f;
    };

    /// All within half of `width` of the line through `points` (their y is not read), gone over `blend` beyond it
    struct TerrainRoadBand {
        Vector<Vec3> points;
        float width = 4.0f;
        float blend = 1.0f;
    };

    /// One rule of PaintTerrain(), in the tile's own metres
    struct TerrainPaintRule {
        uint32_t layer = 0;  ///< of the material, below kTerrainLayers
        Variant<TerrainFill, TerrainSlopeBand, TerrainHeightBand, TerrainCircle, TerrainRoadBand> where;
    };

    /// The weight map of a tile
    struct PaintedTerrain {
        Vector<uint8_t> pixels;                 ///< RGBA, row by row from the -Z edge, each from -X to +X: red, green and blue are the weights of layers 1 to 3
        Array<float, kTerrainLayers> shares{};  ///< of the map that each layer has, layer 0 first
    };

    /**
     * @brief The weight map of @p side x @p side pixels that @p rules paint over the ground of @p field
     *
     * The tile starts as layer 0. Each rule paints its layer over what is there, by as much as it covers a pixel. A refusal for a side that is not a
     * power of two from kMinWeightMapSide to kMaxWeightMapSide, an empty field, and a rule with a parameter out of its domain.
     */
    [[nodiscard]] std::expected<PaintedTerrain, String> PaintTerrain(const HeightField& field, uint32_t side, Span<const TerrainPaintRule> rules);

}  // namespace BECore
