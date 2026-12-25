#pragma once

#include <BECore/Math/Vec3.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Terrain/HeightField.h>
#include <BECore/Types/Types.h>

namespace BECore {

    /// A line that a road or a path lies along, in the space of the node: the ground is cut and filled into a bed under it
    struct TerrainStrip {
        BE_CLASS(TerrainStrip)

        BE_REFLECT_FIELD Vector<Vec3> points;    ///< the line, y the height of what lies on it
        BE_REFLECT_FIELD float width = 4.0f;     ///< of what lies on it
        BE_REFLECT_FIELD float depth = 0.5f;     ///< of the bed below the line
        BE_REFLECT_FIELD float shoulder = 2.0f;  ///< beyond the bed, over which the ground blends back to the heights of the tile

        [[nodiscard]] bool operator==(const TerrainStrip&) const = default;
    };

    /**
     * @brief @p source reshaped by @p strips (`Terrain/CLAUDE.md`, "Strips")
     *
     * A sample within half the width and a cell's diagonal of a line is its bed, at the height of the nearest point of the line minus the depth,
     * so every corner of a triangle under the strip is in it. A later strip wins, and a bed wins over any shoulder. A strip with fewer than two points shapes nothing.
     */
    [[nodiscard]] HeightField CarveTerrainStrips(const HeightField& source, Span<const TerrainStrip> strips);

}  // namespace BECore
