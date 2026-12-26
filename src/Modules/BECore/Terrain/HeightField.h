#pragma once

#include <BECore/Math/Vec2.h>
#include <BECore/Math/Vec3.h>
#include <BECore/Types/Types.h>
#include <cstdint>
#include <expected>

namespace BECore {

    /// A side has 2^m + 1 samples, between these two
    constexpr uint32_t kMinHeightFieldSide = 3;
    constexpr uint32_t kMaxHeightFieldSide = 4097;
    /// The 16-bit sample of a height map that is its highest height
    constexpr float kMaxRawHeightSample = 65535.0f;

    /// Whether a grid may have @p side samples a side
    [[nodiscard]] bool IsHeightFieldSide(uint32_t side);

    /**
     * @brief A square grid of heights over a tile of ground, in metres, centred on the origin in X and Z
     *
     * The samples are row by row from the -Z edge to the +Z edge, each row from -X to +X: a column is along X, a row along Z. A cell is two triangles
     * split along the diagonal from (column, row) to (column + 1, row + 1), as Jolt's `HeightFieldShape` splits it, so a height asked here, the drawn
     * ground and the collider are one surface. The arithmetic is in the `.cpp`, built without floating-point contraction, since physics reads it.
     */
    class HeightField {
    public:
        HeightField() = default;  ///< empty: no samples, no point is covered

        /// @p bytes are little-endian 16-bit samples, 0 for @p minHeight and kMaxRawHeightSample for @p maxHeight, over @p size metres along X and Z
        [[nodiscard]] static std::expected<HeightField, String> FromR16(Span<const uint8_t> bytes, const Vec2& size, float minHeight, float maxHeight);

        /// @p samples are @p side x @p side finite heights in metres
        [[nodiscard]] static std::expected<HeightField, String> FromSamples(Vector<float> samples, uint32_t side, const Vec2& size);

        [[nodiscard]] bool IsEmpty() const {
            return _samples.empty();
        }

        [[nodiscard]] uint32_t Side() const {
            return _side;
        }

        /// Metres along X and Z
        [[nodiscard]] const Vec2& Size() const {
            return _size;
        }

        /// Metres between neighbouring samples along X and Z
        [[nodiscard]] Vec2 Spacing() const;

        [[nodiscard]] Span<const float> Samples() const {
            return {_samples.data(), _samples.size()};
        }

        [[nodiscard]] float Sample(uint32_t column, uint32_t row) const {
            return _samples[size_t{row} * _side + column];
        }

        /// This grid with other heights, as the strips leave it: @p samples and @p bed (1 where a strip laid its bed) are one per sample, finite
        [[nodiscard]] HeightField Reshaped(Vector<float> samples, Vector<uint8_t> bed, float cutDepth) const;

        /// Whether a strip laid its bed over some sample
        [[nodiscard]] bool HasBed() const {
            return !_bed.empty();
        }

        [[nodiscard]] bool IsBed(uint32_t column, uint32_t row) const {
            return HasBed() && _bed[size_t{row} * _side + column] != 0;
        }

        /// How deep the strips reshaped the ground, which every skirt of the tile reaches at least
        [[nodiscard]] float CutDepth() const {
            return _cutDepth;
        }

        /// Where the sample is, its height as Y
        [[nodiscard]] Vec3 Position(uint32_t column, uint32_t row) const;

        /// The normal of a vertex at the sample, from the heights around it (one-sided at the edges of the tile)
        [[nodiscard]] Vec3 SampleNormal(uint32_t column, uint32_t row) const;

        /// Empty outside the tile; a point within rounding of an edge is on it
        [[nodiscard]] Optional<float> HeightAt(float x, float z) const;

        /// The normal of the triangle under (x, z), empty where HeightAt() is
        [[nodiscard]] Optional<Vec3> NormalAt(float x, float z) const;

    private:
        struct Cell {
            uint32_t column;
            uint32_t row;
            float alongX;  ///< 0 to 1 across the cell
            float alongZ;
        };

        [[nodiscard]] Optional<Cell> FindCell(float x, float z) const;

        Vector<float> _samples;
        Vector<uint8_t> _bed;  // empty without a bed
        float _cutDepth = 0.0f;
        uint32_t _side = 0;
        Vec2 _size;
    };

}  // namespace BECore
